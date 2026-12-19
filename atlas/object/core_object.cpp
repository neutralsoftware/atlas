/*
 core_object.cpp
 As part of the Atlas project
 Created by Max Van den Eynde in 2025
 --------------------------------------------------
 Description: Core Object implementation and logic
 Copyright (c) 2025 maxvdec
*/

#include "atlas/core/shader.h"
#include "atlas/light.h"
#include "atlas/object.h"
#include "atlas/tracer/data.h"
#include "atlas/tracer/log.h"
#include "atlas/window.h"
#include "opal/opal.h"
#include <algorithm>
#include <limits>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace {

std::vector<opal::VertexAttributeBinding>
makeInstanceAttributeBindings(const std::shared_ptr<opal::Buffer> &buffer) {
    std::vector<opal::VertexAttributeBinding> bindings;
    bindings.reserve(4);
    std::size_t vec4Size = sizeof(glm::vec4);
    for (unsigned int i = 0; i < 4; ++i) {
        opal::VertexAttribute attribute{
            .name = "instanceModel" + std::to_string(i),
            .type = opal::VertexAttributeType::Float,
            .offset = static_cast<unsigned int>(i * vec4Size),
            .location = static_cast<unsigned int>(6 + i),
            .normalized = false,
            .size = 4,
            .stride = static_cast<unsigned int>(sizeof(glm::mat4)),
            .inputRate = opal::VertexBindingInputRate::Instance,
            .divisor = 1};
        bindings.push_back({attribute, buffer});
    }
    return bindings;
}

std::vector<GPUDirectionalLight>
buildGPUDirectionalLights(const std::vector<DirectionalLight *> &lights,
                          int maxCount) {
    std::vector<GPUDirectionalLight> result;
    int count = std::min(static_cast<int>(lights.size()), maxCount);
    result.reserve(count);
    for (int i = 0; i < count; i++) {
        DirectionalLight *light = lights[i];
        GPUDirectionalLight gpu;
        gpu.direction = glm::vec3(light->direction.x, light->direction.y,
                                  light->direction.z);
        gpu.diffuse = glm::vec3(light->color.r, light->color.g, light->color.b);
        gpu.specular = glm::vec3(light->shineColor.r, light->shineColor.g,
                                 light->shineColor.b);
        gpu._pad1 = 0.0f;
        gpu._pad2 = 0.0f;
        gpu.intensity = light->intensity;
        result.push_back(gpu);
    }
    return result;
}

std::vector<GPUPointLight>
buildGPUPointLights(const std::vector<Light *> &lights, int maxCount) {
    std::vector<GPUPointLight> result;
    int count = std::min(static_cast<int>(lights.size()), maxCount);
    result.reserve(count);
    for (int i = 0; i < count; i++) {
        Light *light = lights[i];
        PointLightConstants plc = light->calculateConstants();
        GPUPointLight gpu;
        gpu.position =
            glm::vec3(light->position.x, light->position.y, light->position.z);
        gpu.diffuse = glm::vec3(light->color.r, light->color.g, light->color.b);
        gpu.specular = glm::vec3(light->shineColor.r, light->shineColor.g,
                                 light->shineColor.b);
        gpu.intensity = light->intensity;
        gpu.constant = plc.constant;
        gpu.linear = plc.linear;
        gpu.quadratic = plc.quadratic;
        gpu.radius = plc.radius;
        gpu._pad1 = 0.0f;
        gpu._pad2 = 0.0f;
        gpu._pad3 = 0.0f;
        result.push_back(gpu);
    }
    return result;
}

std::vector<GPUSpotLight>
buildGPUSpotLights(const std::vector<Spotlight *> &lights, int maxCount) {
    std::vector<GPUSpotLight> result;
    int count = std::min(static_cast<int>(lights.size()), maxCount);
    result.reserve(count);
    for (int i = 0; i < count; i++) {
        Spotlight *light = lights[i];
        GPUSpotLight gpu;
        gpu.position =
            glm::vec3(light->position.x, light->position.y, light->position.z);
        gpu.direction = glm::vec3(light->direction.x, light->direction.y,
                                  light->direction.z);
        gpu.cutOff = light->cutOff;
        gpu.outerCutOff = light->outerCutoff;
        gpu.diffuse = glm::vec3(light->color.r, light->color.g, light->color.b);
        gpu.specular = glm::vec3(light->shineColor.r, light->shineColor.g,
                                 light->shineColor.b);
        gpu._pad1 = 0.0f;
        gpu.intensity = light->intensity;
        gpu.range = light->range;
        gpu._pad4 = 0.0f;
        gpu._pad5 = 0.0f;
        gpu._pad6 = 0.0f;
        result.push_back(gpu);
    }
    return result;
}

std::vector<GPUAreaLight>
buildGPUAreaLights(const std::vector<AreaLight *> &lights, int maxCount) {
    std::vector<GPUAreaLight> result;
    int count = std::min(static_cast<int>(lights.size()), maxCount);
    result.reserve(count);
    for (int i = 0; i < count; i++) {
        AreaLight *light = lights[i];
        GPUAreaLight gpu;
        gpu.position =
            glm::vec3(light->position.x, light->position.y, light->position.z);
        gpu.right = glm::vec3(light->right.x, light->right.y, light->right.z);
        gpu.up = glm::vec3(light->up.x, light->up.y, light->up.z);
        gpu.size = glm::vec2(light->size.width, light->size.height);
        gpu.diffuse = glm::vec3(light->color.r, light->color.g, light->color.b);
        gpu.specular = glm::vec3(light->shineColor.r, light->shineColor.g,
                                 light->shineColor.b);
        gpu.angle = light->angle;
        gpu.castsBothSides = light->castsBothSides ? 1 : 0;
        gpu._pad1 = 0.0f;
        gpu._pad2 = 0.0f;
        gpu._pad3 = 0.0f;
        gpu._pad4 = 0.0f;
        gpu._pad5 = 0.0f;
        gpu._pad6 = 0.0f;
        gpu.intensity = light->intensity;
        gpu.range = light->range;
        gpu._pad9 = 0.0f;
        result.push_back(gpu);
    }
    return result;
}

} // namespace

std::vector<LayoutDescriptor> CoreVertex::getLayoutDescriptors() {
    return {{"position", 0, 3, opal::VertexAttributeType::Float, false,
             sizeof(CoreVertex), offsetof(CoreVertex, position)},
            {"color", 1, 4, opal::VertexAttributeType::Float, false,
             sizeof(CoreVertex), offsetof(CoreVertex, color)},
            {"textureCoordinates", 2, 2, opal::VertexAttributeType::Float,
             false, sizeof(CoreVertex),
             offsetof(CoreVertex, textureCoordinate)},
            {"normal", 3, 3, opal::VertexAttributeType::Float, false,
             sizeof(CoreVertex), offsetof(CoreVertex, normal)},
            {"tangent", 4, 3, opal::VertexAttributeType::Float, false,
             sizeof(CoreVertex), offsetof(CoreVertex, tangent)},
            {"bitangent", 5, 3, opal::VertexAttributeType::Float, false,
             sizeof(CoreVertex), offsetof(CoreVertex, bitangent)},
            {"joints", 10, 4, opal::VertexAttributeType::UnsignedInt, false,
             sizeof(CoreVertex), offsetof(CoreVertex, joints)},
            {"weights", 11, 4, opal::VertexAttributeType::Float, false,
             sizeof(CoreVertex), offsetof(CoreVertex, weights)},
            {"normalAndPbrUvOffset", 12, 4, opal::VertexAttributeType::Float,
             false, sizeof(CoreVertex), offsetof(CoreVertex, normalAndPbrUvOffset)},
            {"aoUvOffset", 13, 2, opal::VertexAttributeType::Float, false,
             sizeof(CoreVertex), offsetof(CoreVertex, aoUvOffset)}};
}

CoreObject::CoreObject() : vao(nullptr), vbo(nullptr), ebo(nullptr) {
    if (opal::Device::globalInstance != nullptr) {
        shaderProgram = ShaderProgram::defaultProgram();
    }
}

void CoreObject::attachProgram(const ShaderProgram &program) {
    shaderProgram = program;
    if (shaderProgram.programId == 0) {
        shaderProgram.compile();
    }
    this->refreshPipeline();
}

void CoreObject::createAndAttachProgram(VertexShader &vertexShader,
                                        FragmentShader &fragmentShader) {
    if (vertexShader.shaderId == 0) {
        vertexShader.compile();
    }

    if (fragmentShader.shaderId == 0) {
        fragmentShader.compile();
    }

    shaderProgram = ShaderProgram(vertexShader, fragmentShader);
    shaderProgram.compile();
    this->refreshPipeline();
}

void CoreObject::renderColorWithTexture() {
    useColor = true;
    useTexture = true;
}

void CoreObject::renderOnlyColor() {
    useColor = true;
    useTexture = false;
}

void CoreObject::renderOnlyTexture() {
    useColor = false;
    useTexture = true;
}

void CoreObject::attachTexture(const Texture &tex) {
    textures.push_back(tex);
    useTexture = true;
    useColor = false;
}

void CoreObject::setColor(const Color &color) {
    for (auto &vertex : vertices) {
        vertex.color = color;
    }
    useColor = true;
    useTexture = false;
    material.albedo = color;
}

void CoreObject::attachVertices(const std::vector<CoreVertex> &newVertices) {
    if (newVertices.empty()) {
        throw std::runtime_error("Cannot attach empty vertex array");
    }

    vertices = newVertices;
    importedRenderBounds.reset();
    importedDrawRanges.clear();
    invalidateMeshDraws();
}

void CoreObject::attachIndices(const std::vector<Index> &newIndices) {
    indices = newIndices;
    importedDrawRanges.clear();
    invalidateMeshDraws();
}

void CoreObject::setPosition(const Position3d &newPosition) {
    Position3d oldPosition = position;
    Position3d delta = newPosition - oldPosition;
    position = newPosition;

    if (!instances.empty()) {
        for (auto &instance : instances) {
            instance.position += delta;
            instance.updateModelMatrix();
        }
    }

    if (light != nullptr) {
        light->position += delta;
    }

    updateModelMatrix();
}

void CoreObject::setRotation(const Rotation3d &newRotation) {
    const glm::quat oldQuat = rotationQuat;
    rotation = newRotation;
    rotationQuat = glm::normalize(rotation.toGlmQuat());

    if (!instances.empty()) {
        const glm::quat deltaQuat = rotationQuat * glm::inverse(oldQuat);
        for (auto &instance : instances) {
            glm::quat instQuat = glm::normalize(instance.rotation.toGlmQuat());
            instQuat = glm::normalize(deltaQuat * instQuat);
            instance.rotation = Rotation3d::fromGlmQuat(instQuat);
            instance.updateModelMatrix();
        }
    }

    updateModelMatrix();
}

void CoreObject::setRotationQuat(const glm::quat &quat) {
    const glm::quat oldQuat = rotationQuat;
    rotationQuat = glm::normalize(quat);
    rotation = Rotation3d::fromGlmQuat(rotationQuat);

    if (!instances.empty()) {
        const glm::quat deltaQuat = rotationQuat * glm::inverse(oldQuat);
        for (auto &instance : instances) {
            glm::quat instQuat = glm::normalize(instance.rotation.toGlmQuat());
            instQuat = glm::normalize(deltaQuat * instQuat);
            instance.rotation = Rotation3d::fromGlmQuat(instQuat);
            instance.updateModelMatrix();
        }
    }

    updateModelMatrix();
}

void CoreObject::setScale(const Scale3d &newScale) {
    Scale3d oldScale = scale;
    scale = newScale;

    if (!instances.empty()) {
        const auto computeFactor = [](double newValue, double oldValue) {
            const double epsilon = std::numeric_limits<double>::epsilon();
            if (std::abs(oldValue) <= epsilon) {
                return newValue;
            }
            return newValue / oldValue;
        };

        double factorX = computeFactor(newScale.x, oldScale.x);
        double factorY = computeFactor(newScale.y, oldScale.y);
        double factorZ = computeFactor(newScale.z, oldScale.z);

        for (auto &instance : instances) {
            instance.scale = {instance.scale.x * factorX,
                              instance.scale.y * factorY,
                              instance.scale.z * factorZ};
            instance.updateModelMatrix();
        }
    }

    updateModelMatrix();
}

void CoreObject::move(const Position3d &delta) {
    setPosition(position + delta);
}

void CoreObject::rotate(const Rotation3d &delta) {
    setRotation(rotation + delta);
}

void CoreObject::lookAt(const Position3d &target, const Normal3d &up) {
    glm::vec3 pos = position.toGlm();
    glm::vec3 targetPos = target.toGlm();
    glm::vec3 upVec = up.toGlm();

    glm::vec3 forward = targetPos - pos;
    const float forwardLength = glm::length(forward);
    if (!std::isfinite(forwardLength) || forwardLength < 0.000001f)
        return;
    forward /= forwardLength;
    const float upLength = glm::length(upVec);
    if (!std::isfinite(upLength) || upLength < 0.000001f)
        upVec = glm::vec3(0.0f, 1.0f, 0.0f);
    else
        upVec /= upLength;
    if (std::abs(glm::dot(forward, upVec)) > 0.999f)
        upVec = std::abs(forward.z) < 0.9f ? glm::vec3(0.0f, 0.0f, 1.0f)
                                        : glm::vec3(1.0f, 0.0f, 0.0f);

    glm::vec3 right = glm::normalize(glm::cross(forward, upVec));

    glm::vec3 realUp = glm::cross(right, forward);

    glm::mat3 rotMatrix;
    rotMatrix[0] = right;    // X-axis
    rotMatrix[1] = realUp;   // Y-axis
    rotMatrix[2] = -forward; // Z-axis (negative because OpenGL looks down -Z)

    float pitch, yaw, roll;

    pitch = glm::degrees(asin(glm::clamp(rotMatrix[2][1], -1.0f, 1.0f)));

    if (abs(cos(glm::radians(pitch))) > 0.00001f) {
        yaw = glm::degrees(atan2(-rotMatrix[2][0], rotMatrix[2][2]));
        roll = glm::degrees(atan2(-rotMatrix[0][1], rotMatrix[1][1]));
    } else {
        yaw = glm::degrees(atan2(rotMatrix[1][0], rotMatrix[0][0]));
        roll = 0.0f;
    }

    rotation = Rotation3d{pitch, yaw, roll};
    rotationQuat = glm::normalize(rotation.toGlmQuat());
    updateModelMatrix();
}

void CoreObject::updateModelMatrix() {
    glm::mat4 scale_matrix = glm::scale(glm::mat4(1.0f), scale.toGlm());

    glm::mat4 rotation_matrix = glm::mat4_cast(rotationQuat);

    glm::mat4 translation_matrix =
        glm::translate(glm::mat4(1.0f), position.toGlm());

    model = translation_matrix * rotation_matrix * scale_matrix;
}

void CoreObject::initialize() {
    if (shaderProgram.shader == nullptr && shaderProgram.programId == 0) {
        shaderProgram = ShaderProgram::defaultProgram();
    }
    for (auto &component : components) {
        component->init();
    }

    if (vertices.empty()) {
        throw std::runtime_error("No vertices attached to the object");
    }

    invalidateMeshDraws();

    vbo = opal::Buffer::create(
        opal::BufferUsage::VertexBuffer, vertices.size() * sizeof(CoreVertex),
        vertices.data(), opal::MemoryUsageType::CPUToGPU, id);

    ebo.reset();
    if (!indices.empty()) {
        ebo = opal::Buffer::create(
            opal::BufferUsage::IndexArray, indices.size() * sizeof(Index),
            indices.data(), opal::MemoryUsageType::CPUToGPU, id);
    }

    vao = createMeshDrawingState(ebo);

    if (this->pipeline == nullptr) {
        this->pipeline = opal::Pipeline::create();
    }

    std::vector<LayoutDescriptor> layoutDescriptors =
        CoreVertex::getLayoutDescriptors();

    std::vector<opal::VertexAttribute> vertexAttributes;
    opal::VertexBinding vertexBinding;

    vertexAttributes.reserve(layoutDescriptors.size());
    for (const auto &attr : layoutDescriptors) {
        vertexAttributes.push_back(opal::VertexAttribute{
            .name = attr.name,
            .type = attr.type,
            .offset = static_cast<unsigned int>(attr.offset),
            .location = static_cast<unsigned int>(attr.layoutPos),
            .normalized = attr.normalized,
            .size = static_cast<unsigned int>(attr.size),
            .stride = static_cast<unsigned int>(attr.stride),
            .inputRate = opal::VertexBindingInputRate::Vertex,
            .divisor = 0});
    }

    vertexBinding = opal::VertexBinding{(unsigned int)layoutDescriptors[0].stride,
                                        opal::VertexBindingInputRate::Vertex};

    for (const auto &binding : makeInstanceAttributeBindings({}))
        vertexAttributes.push_back(binding.attribute);

    this->pipeline->setVertexAttributes(vertexAttributes, vertexBinding);

    vao->unbind();
    prepareLodGeometry();
}

std::shared_ptr<opal::DrawingState> CoreObject::createMeshDrawingState(
    const std::shared_ptr<opal::Buffer> &indexBuffer,
    const std::shared_ptr<opal::Buffer> &instanceBuffer,
    const std::shared_ptr<opal::Buffer> &vertexBuffer) const {
    const auto &source = vertexBuffer ? vertexBuffer : vbo;
    auto state = opal::DrawingState::create(source, indexBuffer);
#ifdef OPENGL
    std::vector<opal::VertexAttributeBinding> bindings;
    for (const auto &attr : CoreVertex::getLayoutDescriptors()) {
        bindings.push_back({{
            .name = attr.name,
            .type = attr.type,
            .offset = static_cast<unsigned int>(attr.offset),
            .location = static_cast<unsigned int>(attr.layoutPos),
            .normalized = attr.normalized,
            .size = static_cast<unsigned int>(attr.size),
            .stride = static_cast<unsigned int>(attr.stride),
            .inputRate = opal::VertexBindingInputRate::Vertex,
        }, source});
    }
    if (instanceBuffer) {
        auto instanceBindings = makeInstanceAttributeBindings(instanceBuffer);
        bindings.insert(bindings.end(), instanceBindings.begin(), instanceBindings.end());
    }
    state->configureAttributes(bindings);
#else
    state->instanceBuffer = instanceBuffer;
#endif
    return state;
}

std::optional<std::shared_ptr<opal::Pipeline>> CoreObject::getPipeline() {
    if (this->pipeline == nullptr) {
        return std::nullopt;
    }
    return this->pipeline;
}

void CoreObject::setPipeline(std::shared_ptr<opal::Pipeline> &newPipeline) {
    this->pipeline = newPipeline;
}

void CoreObject::refreshPipeline() {
    if (Window::mainWindow == nullptr) {
        return;
    }

    auto unbuiltPipeline = opal::Pipeline::create();

    Window &window = *Window::mainWindow;

    int viewportWidth = window.viewportWidth;
    int viewportHeight = window.viewportHeight;
    if (viewportWidth == 0 || viewportHeight == 0) {
        Size2d size = window.getSize();
        viewportWidth = static_cast<int>(size.width);
        viewportHeight = static_cast<int>(size.height);
    }

    unbuiltPipeline->setViewport(window.viewportX, window.viewportY,
                                 viewportWidth, viewportHeight);
    unbuiltPipeline->setPrimitiveStyle(window.primitiveStyle);
    unbuiltPipeline->setLineWidth(window.lineWidth);
    unbuiltPipeline->setRasterizerMode(window.rasterizerMode);
    unbuiltPipeline->setCullMode(window.cullMode);
    unbuiltPipeline->setFrontFace(window.frontFace);
    unbuiltPipeline->enableDepthTest(window.useDepth);
    unbuiltPipeline->setDepthCompareOp(window.depthCompareOp);
    unbuiltPipeline->enableBlending(window.useBlending);
    unbuiltPipeline->setBlendFunc(window.srcBlend, window.dstBlend);
    unbuiltPipeline->enableMultisampling(window.useMultisampling);

    this->pipeline = this->shaderProgram.requestPipeline(unbuiltPipeline);
}

void CoreObject::bindSkin(opal::Pipeline &target) const {
    target.setUniform1i("hasSkin", 0);
}

void CoreObject::setDecal(bool enabled, float surfaceOffset) {
    decalEnabled = enabled;
    decalOffset = std::isfinite(surfaceOffset) ? std::max(surfaceOffset, 0.0001f)
                                               : 0.004f;
}

void CoreObject::drawDecal(
    const std::shared_ptr<opal::Pipeline> &decalPipeline,
    const std::shared_ptr<opal::CommandBuffer> &commands,
    const glm::mat4 &decalView, const glm::mat4 &decalProjection) {
    if (!isVisible || vao == nullptr)
        return;

    const auto findTexture = [&](TextureType type) -> const Texture * {
        if (!useTexture)
            return nullptr;
        const auto it = std::find_if(textures.begin(), textures.end(),
                                    [type](const Texture &texture) {
                                        return texture.type == type &&
                                               (texture.texture || texture.id != 0);
                                    });
        return it == textures.end() ? nullptr : &*it;
    };
    auto &target = *decalPipeline;
    const auto *instancePass = instances.empty() ? nullptr :
        &prepareInstanceDraws(decalProjection * decalView,
                              glm::vec3(glm::inverse(decalView)[3]), false);
    target.bind();
    const auto *color = findTexture(TextureType::Color);
    const auto *opacity = findTexture(TextureType::Opacity);
    if (color != nullptr && opacity != nullptr && color->id == opacity->id)
        opacity = nullptr;
    const auto bindTexture = [&](const char *name, const Texture *texture, int slot) {
        if (texture == nullptr)
            return;
        if (texture->texture)
            target.bindTexture(name, texture->texture, slot, id);
        else
            target.bindTexture2D(name, texture->id, slot, id);
    };
    target.setUniformMat4f("model", model);
    target.setUniformMat4f("view", decalView);
    target.setUniformMat4f("projection", decalProjection);
    target.setUniform1f("decalOffset", decalOffset);
    bindSkin(target);
    target.setUniform1i("isInstanced", !instances.empty());
    target.setUniform4f("decalTint", material.albedo.r, material.albedo.g,
                        material.albedo.b, material.albedo.a);
    target.setUniform2f("decalTextureScale", material.textureScale[0],
                        material.textureScale[1]);
    target.setUniform2f("decalTextureOffset", material.textureOffset[0],
                        material.textureOffset[1]);
    target.setUniform1i("hasDecalColor", color != nullptr);
    target.setUniform1i("hasDecalOpacity", opacity != nullptr);
    bindTexture("decalColor", color, 0);
    bindTexture("decalOpacity", opacity, 1);

    commands->bindPipeline(decalPipeline);
    if (instancePass) {
        drawInstanceBatches(commands, *instancePass);
    } else {
        commands->bindDrawingState(vao);
        if (indices.empty())
            commands->draw(vertices.size(), 1, 0, 0, id);
        else
            commands->drawIndexed(indices.size(), 1, 0, 0, 0, id);
    }
    commands->unbindDrawingState();
}

bool CoreObject::intersectsRenderFrustum(const glm::mat4 &clipFromWorld) const {
    if (!importedRenderBounds || !instances.empty())
        return true;
    return intersectsClipBounds(glm::transpose(clipFromWorld * model),
                                *importedRenderBounds);
}

bool CoreObject::intersectsClipBounds(const glm::mat4 &rows,
                                     const RenderBounds &bounds) {
    const auto center = bounds.minimum * 0.5f + bounds.maximum * 0.5f;
    const auto extent = bounds.maximum * 0.5f - bounds.minimum * 0.5f;
    for (int axis = 0; axis < 3; ++axis) {
        glm::vec4 lower = rows[3] + rows[axis];
#ifdef GLM_FORCE_DEPTH_ZERO_TO_ONE
        if (axis == 2)
            lower = rows[2];
#endif
        const glm::vec4 sides[] = {lower, rows[3] - rows[axis]};
        for (const auto &plane : sides) {
            if (glm::dot(plane, glm::vec4(center, 1.0f)) +
                    glm::dot(glm::abs(glm::vec3(plane)), extent) <
                -0.0001f)
                return false;
        }
    }
    return true;
}

void CoreObject::render(float dt,
                        std::shared_ptr<opal::CommandBuffer> commandBuffer,
                        bool updatePipeline) {
    renderUsingProgram(dt, std::move(commandBuffer), updatePipeline, shaderProgram);
}

void CoreObject::renderUsingProgram(
    float dt, std::shared_ptr<opal::CommandBuffer> commandBuffer,
    bool updatePipeline, const ShaderProgram &program, bool shadowPass) {
    if (!isVisible || isDecal()) {
        return;
    }
    if (program.programId == 0) {
        atlas_error("Shader program not compiled.");
        return;
    }

    prepareLodGeometry();
    auto *window = Window::mainWindow;
    const auto *camera = window ? window->getCamera() : nullptr;
    const bool instanced = !instances.empty() &&
        std::ranges::find(program.capabilities, ShaderCapability::Instances) !=
            program.capabilities.end();
    const auto eye = shadowPass && camera ? camera->position.toGlm()
        : instanced || lodDistances[0] > 0.0f ? glm::vec3(glm::inverse(view)[3]) : glm::vec3(0);
    const InstancePass *instancePass = nullptr;
    size_t lod = 0;
    if (instanced) {
        instancePass = &prepareInstanceDraws(projection * view, eye, true, shadowPass);
        if (std::ranges::all_of(instancePass->batches, [](const auto &batch) { return !batch.state; }))
            return;
    } else if (lodDistances[0] > 0.0f) {
        const auto offset = glm::vec3(model[3]) - eye;
        const auto distance = glm::dot(offset, offset);
        if (lodDistances[2] > 0.0f && distance > lodDistances[2] * lodDistances[2])
            return;
        lod = selectLod(distance);
    }

    if (shadowPass && pipeline) {
        pipeline->setUniform1i("isInstanced", instanced);
        pipeline->setUniformMat4f("model", model);
        pipeline->setUniformMat4f("view", view);
        pipeline->setUniformMat4f("projection", projection);
        bindSkin(*pipeline);
        commandBuffer->bindPipeline(pipeline);
        if (instancePass) {
            drawInstanceBatches(commandBuffer, *instancePass);
        } else if (lod != 0) {
            const auto &geometry = lodGeometry[lod - 1];
            commandBuffer->bindDrawingState(geometry.state);
            commandBuffer->drawIndexed(geometry.indexCount, 1, 0, 0, 0, id);
        } else {
            commandBuffer->bindDrawingState(vao);
            if (indices.empty())
                commandBuffer->draw(vertices.size(), 1, 0, 0, id);
            else
                commandBuffer->drawIndexed(indices.size(), 1, 0, 0, 0, id);
        }
        commandBuffer->unbindDrawingState();
        return;
    }

    if (TracerServices::getInstance().isOk()) {
        DebugObjectPacket debugPacket{};
        debugPacket.drawCallsForObject = 1;
        debugPacket.frameCount = Window::mainWindow != nullptr &&
                                         Window::mainWindow->device != nullptr
                                     ? Window::mainWindow->device->frameCount
                                     : 0;
        const auto fullIndexCount = indices.empty() ? vertices.size() : indices.size();
        if (instancePass) {
            debugPacket.drawCallsForObject = 0;
            uint64_t triangles = 0;
            for (size_t i = 0; i < instancePass->batches.size(); ++i) {
                const auto count = instancePass->batches[i].indices.size();
                if (count == 0)
                    continue;
                ++debugPacket.drawCallsForObject;
                triangles += (i == 0 ? fullIndexCount : lodGeometry[i - 1].indexCount) /
                             3 * static_cast<uint64_t>(count);
            }
            debugPacket.triangleCount = static_cast<uint32_t>(
                std::min<uint64_t>(triangles, std::numeric_limits<uint32_t>::max()));
        } else {
            debugPacket.triangleCount = static_cast<uint32_t>(
                (lod == 0 ? fullIndexCount : lodGeometry[lod - 1].indexCount) / 3);
        }
        debugPacket.vertexBufferSizeMb =
            static_cast<float>(sizeof(CoreVertex) * vertices.size()) /
            (1024.0f * 1024.0f);
        debugPacket.indexBufferSizeMb =
            static_cast<float>(sizeof(Index) * indices.size()) /
            (1024.0f * 1024.0f);
        debugPacket.textureCount = static_cast<uint32_t>(textures.size());
        debugPacket.materialCount = 1;
        debugPacket.objectType = DebugObjectType::StaticMesh;
        debugPacket.objectId = this->id;
        debugPacket.send();
    }

    if (updatePipeline || this->pipeline == nullptr) {
        this->refreshPipeline();
    }

    if (this->pipeline != nullptr) {
        this->pipeline->bind();
    } else {
        throw std::runtime_error(
            "Pipeline not created - call refreshPipeline() first");
    }

    this->pipeline->setUniform1i("isInstanced", instanced);
    if (instanced) {
        this->pipeline->setUniform3f("windField", instanceWind.x, instanceWind.y,
                                    window ? window->getTime() : 0.0f);
        this->pipeline->setUniform1i("varyFoliageColor", varyFoliageColor);
    }
    bindSkin(*this->pipeline);
    this->pipeline->setUniformMat4f("model", model);
    this->pipeline->setUniformMat4f("view", view);
    this->pipeline->setUniformMat4f("projection", projection);

    this->pipeline->setUniform1i("useColor", useColor ? 1 : 0);
    this->pipeline->setUniform1i("useTexture", useTexture ? 1 : 0);

    int boundTextures = 0;
    int boundCubemaps = 0;

    const bool shaderSupportsTextures =
        std::find(program.capabilities.begin(),
                  program.capabilities.end(),
                  ShaderCapability::Textures) !=
        program.capabilities.end();

    if (shaderSupportsTextures) {
        this->pipeline->setUniform1i("textureCount", 0);
        this->pipeline->setUniform1i("cubeMapCount", 0);
    }

    if (!textures.empty() && useTexture && shaderSupportsTextures) {
        int count = std::min((int)textures.size(), 10);
        this->pipeline->setUniform1i("textureCount", count);

        for (int i = 0; i < count; i++) {
            std::string uniformName = "texture" + std::to_string(i + 1) + "";
            if (textures[i].texture != nullptr) {
                this->pipeline->bindTexture(uniformName, textures[i].texture, i,
                                            id);
            } else {
                this->pipeline->bindTexture2D(uniformName, textures[i].id, i,
                                              id);
            }
            boundTextures++;
        }

        this->pipeline->setUniform1i("cubeMapCount", 5);
        for (int i = 0; i < 5; i++) {
            std::string uniformName = "cubeMap" + std::to_string(i + 1) + "";
            this->pipeline->setUniform1i(uniformName, i + 10);
        }

        for (int i = 0; i < count; i++) {
            std::string uniformName = "textureTypes[" + std::to_string(i) + "]";
            this->pipeline->setUniform1i(uniformName,
                                         static_cast<int>(textures[i].type));
        }
    }
    if (shaderSupportsTextures) {
        this->pipeline->setUniform1f("alphaCutoff", material.alphaCutoff);
        this->pipeline->setUniform1f("albedoAlpha", material.albedo.a);
        this->pipeline->setUniform1f("normalMapStrength",
                                     material.normalMapStrength);
        this->pipeline->setUniform1i("useNormalMap",
                                     material.useNormalMap ? 1 : 0);
        this->pipeline->setUniform2f("textureScale", material.textureScale[0],
                                     material.textureScale[1]);
        this->pipeline->setUniform2f("textureOffset", material.textureOffset[0],
                                     material.textureOffset[1]);
        if (useDeferredRendering)
            this->pipeline->setUniform3f("detailNormal", material.detailNormalOffset.x,
                                         material.detailNormalOffset.y, material.detailNormalScale);
        if (Window::mainWindow != nullptr &&
            Window::mainWindow->getCamera() != nullptr) {
            this->pipeline->setUniform3f(
                "cameraPosition", Window::mainWindow->getCamera()->position.x,
                Window::mainWindow->getCamera()->position.y,
                Window::mainWindow->getCamera()->position.z);
        }
    }

    if (std::find(program.capabilities.begin(),
                  program.capabilities.end(),
                  ShaderCapability::Material) !=
        program.capabilities.end()) {
        this->pipeline->setUniform3f("material.albedo", material.albedo.r,
                                     material.albedo.g, material.albedo.b);
        this->pipeline->setUniform1f("material.metallic", material.metallic);
        this->pipeline->setUniform1f("material.roughness", material.roughness);
        this->pipeline->setUniform1f("material.ao", material.ao);
        this->pipeline->setUniform1f("material.reflectivity",
                                     material.reflectivity);
        this->pipeline->setUniform1f("material.transmittance",
                                     material.transmittance);
        this->pipeline->setUniform1f("material.ior", material.ior);
        this->pipeline->setUniform1f("material.abbeNumber",
                                     material.abbeNumber);
        this->pipeline->setUniform3f(
            "material.attenuationColor", material.attenuationColor.r,
            material.attenuationColor.g, material.attenuationColor.b);
        this->pipeline->setUniform1f("material.attenuationDistance",
                                     material.attenuationDistance);
        this->pipeline->setUniform1f("material.isVolume",
                                     material.isVolume ? 1.0f : 0.0f);
        this->pipeline->setUniform1f("material.volumeDensity",
                                     material.volumeDensity);
        this->pipeline->setUniform3f(
            "material.volumeAbsorptionColor", material.volumeAbsorptionColor.r,
            material.volumeAbsorptionColor.g, material.volumeAbsorptionColor.b);
        this->pipeline->setUniform1f("material.volumeAbsorptionStrength",
                                     material.volumeAbsorptionStrength);
        this->pipeline->setUniform3f(
            "material.volumeScatteringColor", material.volumeScatteringColor.r,
            material.volumeScatteringColor.g, material.volumeScatteringColor.b);
        this->pipeline->setUniform1f("material.volumeScatteringStrength",
                                     material.volumeScatteringStrength);

        this->pipeline->setUniform3f("material.emissiveColor", material.emissiveColor.r,
                                     material.emissiveColor.g, material.emissiveColor.b);
        this->pipeline->setUniform1f("material.emissiveIntensity", material.emissiveIntensity);
        this->pipeline->setUniform3f("albedo", material.albedo.r,
                                     material.albedo.g, material.albedo.b);
        this->pipeline->setUniform1f("metallic", material.metallic);
        this->pipeline->setUniform1f("roughness", material.roughness);
        this->pipeline->setUniform1f("ao", material.ao);
        this->pipeline->setUniform1f("reflectivity", material.reflectivity);
    }

    const bool shaderSupportsIbl =
        std::find(program.capabilities.begin(),
                  program.capabilities.end(),
                  ShaderCapability::IBL) != program.capabilities.end();

    bool hasHdrEnvironment = std::any_of(
        textures.begin(), textures.end(), [](const Texture &texture) {
            return texture.type == TextureType::HDR;
        });

    const bool useIbl = shaderSupportsIbl && hasHdrEnvironment;
    this->pipeline->setUniformBool("useIBL", useIbl);

    if (std::find(program.capabilities.begin(),
                  program.capabilities.end(),
                  ShaderCapability::Lighting) !=
        program.capabilities.end()) {
        Window *window = Window::mainWindow;
        Scene *scene = window->getCurrentScene();

        // Set ambient light
        Color ambientColor = scene->getAmbientColor();
        float ambientIntensity = scene->getAmbientIntensity();
        if (!useIbl && scene->isAutomaticAmbientEnabled()) {
            ambientColor = scene->getAutomaticAmbientColor();
            ambientIntensity = scene->getAutomaticAmbientIntensity();
        }
        this->pipeline->setUniform4f("ambientLight.color", ambientColor.r,
                                     ambientColor.g, ambientColor.b, 1.0f);
        this->pipeline->setUniform1f("ambientLight.intensity",
                                     ambientIntensity);

        this->pipeline->setUniform3f(
            "cameraPosition", window->getCamera()->position.x,
            window->getCamera()->position.y, window->getCamera()->position.z);

        int dirLightCount = std::min((int)scene->directionalLights.size(), 256);
        this->pipeline->setUniform1i("directionalLightCount", dirLightCount);

        if (dirLightCount > 0) {
            auto gpuDirLights = buildGPUDirectionalLights(
                scene->directionalLights, dirLightCount);
            this->pipeline->bindBuffer("DirectionalLights", gpuDirLights);
        }

        int pointLightCount = std::min((int)scene->pointLights.size(), 256);
        this->pipeline->setUniform1i("pointLightCount", pointLightCount);

        if (pointLightCount > 0) {
            auto gpuPointLights =
                buildGPUPointLights(scene->pointLights, pointLightCount);
            this->pipeline->bindBuffer("PointLights", gpuPointLights);
        }

        int spotlightCount = std::min((int)scene->spotlights.size(), 256);
        this->pipeline->setUniform1i("spotlightCount", spotlightCount);

        if (spotlightCount > 0) {
            auto gpuSpotLights =
                buildGPUSpotLights(scene->spotlights, spotlightCount);
            this->pipeline->bindBuffer("SpotLights", gpuSpotLights);
        }

        int areaLightCount = std::min((int)scene->areaLights.size(), 256);
        this->pipeline->setUniform1i("areaLightCount", areaLightCount);

        if (areaLightCount > 0) {
            auto gpuAreaLights =
                buildGPUAreaLights(scene->areaLights, areaLightCount);
            this->pipeline->bindBuffer("AreaLights", gpuAreaLights);
        }
    }

    if (std::find(program.capabilities.begin(),
                  program.capabilities.end(),
                  ShaderCapability::LightDeferred) !=
        program.capabilities.end()) {
        Window *window = Window::mainWindow;
        RenderTarget *gBuffer = window->gBuffer.get();
        this->pipeline->bindTexture2D("gPosition", gBuffer->gPosition.id,
                                      boundTextures, id);
        boundTextures++;

        this->pipeline->bindTexture2D("gNormal", gBuffer->gNormal.id,
                                      boundTextures, id);
        boundTextures++;

        this->pipeline->bindTexture2D("gAlbedoSpec", gBuffer->gAlbedoSpec.id,
                                      boundTextures, id);
        boundTextures++;

        this->pipeline->bindTexture2D("gMaterial", gBuffer->gMaterial.id,
                                      boundTextures, id);
        boundTextures++;
    }

    if (std::find(program.capabilities.begin(),
                  program.capabilities.end(),
                  ShaderCapability::Shadows) !=
        program.capabilities.end()) {
        for (int i = 0; i < 5; i++) {
            std::string uniformName = "cubeMap" + std::to_string(i + 1);
            this->pipeline->setUniform1i(uniformName, i + 10);
        }
        Scene *scene = Window::mainWindow->currentScene;

        int boundParameters = 0;

        for (auto *light : scene->directionalLights) {
            if (!light->doesCastShadows) {
                continue;
            }
            if (light->shadowRenderTarget == nullptr) {
                continue;
            }
            if (boundTextures >= 16) {
                break;
            }

            std::string baseName =
                "shadowParams[" + std::to_string(boundParameters) + "]";
            this->pipeline->bindTexture2D(baseName + ".textureIndex",
                                          light->shadowRenderTarget->texture.id,
                                          boundTextures, id);
            this->pipeline->setUniform1i(baseName + ".textureIndex",
                                         boundTextures);
            ShadowParams shadowParams = light->lastShadowParams;
            this->pipeline->setUniformMat4f(baseName + ".lightView",
                                            shadowParams.lightView);
            this->pipeline->setUniformMat4f(baseName + ".lightProjection",
                                            shadowParams.lightProjection);
#ifdef METAL
            this->pipeline->setUniform1f(baseName + ".bias0",
                                         shadowParams.bias);
#else
            this->pipeline->setUniform1f(baseName + ".bias", shadowParams.bias);
#endif
            this->pipeline->setUniform1i(baseName + ".lightType", 0);

            boundParameters++;
            boundTextures++;
        }

        for (auto *light : scene->spotlights) {
            if (!light->doesCastShadows) {
                continue;
            }
            if (light->shadowRenderTarget == nullptr) {
                continue;
            }
            if (boundTextures >= 16) {
                break;
            }

            std::string baseName =
                "shadowParams[" + std::to_string(boundParameters) + "]";
            this->pipeline->bindTexture2D(baseName + ".textureIndex",
                                          light->shadowRenderTarget->texture.id,
                                          boundTextures, id);
            this->pipeline->setUniform1i(baseName + ".textureIndex",
                                         boundTextures);
            ShadowParams shadowParams = light->lastShadowParams;
            this->pipeline->setUniformMat4f(baseName + ".lightView",
                                            shadowParams.lightView);
            this->pipeline->setUniformMat4f(baseName + ".lightProjection",
                                            shadowParams.lightProjection);
#ifdef METAL
            this->pipeline->setUniform1f(baseName + ".bias0",
                                         shadowParams.bias);
#else
            this->pipeline->setUniform1f(baseName + ".bias", shadowParams.bias);
#endif
            this->pipeline->setUniform1i(baseName + ".lightType", 1);

            boundParameters++;
            boundTextures++;
        }

        for (auto *light : scene->areaLights) {
            if (!light->doesCastShadows) {
                continue;
            }
            if (light->shadowRenderTarget == nullptr) {
                continue;
            }
            if (boundTextures >= 16) {
                break;
            }

            std::string baseName =
                "shadowParams[" + std::to_string(boundParameters) + "]";
            this->pipeline->bindTexture2D(baseName + ".textureIndex",
                                          light->shadowRenderTarget->texture.id,
                                          boundTextures, id);
            this->pipeline->setUniform1i(baseName + ".textureIndex",
                                         boundTextures);
            ShadowParams shadowParams = light->lastShadowParams;
            this->pipeline->setUniformMat4f(baseName + ".lightView",
                                            shadowParams.lightView);
            this->pipeline->setUniformMat4f(baseName + ".lightProjection",
                                            shadowParams.lightProjection);
#ifdef METAL
            this->pipeline->setUniform1f(baseName + ".bias0",
                                         shadowParams.bias);
#else
            this->pipeline->setUniform1f(baseName + ".bias", shadowParams.bias);
#endif
            this->pipeline->setUniform1i(baseName + ".lightType", 2);

            boundParameters++;
            boundTextures++;
        }

        for (auto *light : scene->pointLights) {
            if (!light->doesCastShadows) {
                continue;
            }
            if (light->shadowRenderTarget == nullptr) {
                continue;
            }
            if (boundTextures + 6 >= 16) {
                break;
            }

            std::string baseName =
                "shadowParams[" + std::to_string(boundParameters) + "]";
            this->pipeline->bindTextureCubemap(
                baseName + ".textureIndex",
                light->shadowRenderTarget->texture.id, 10 + boundCubemaps, id);
            this->pipeline->setUniform1i(baseName + ".textureIndex",
                                         boundCubemaps);
            this->pipeline->setUniform1f(baseName + ".farPlane",
                                         light->distance);
            this->pipeline->setUniform3f(baseName + ".lightPos",
                                         light->position.x, light->position.y,
                                         light->position.z);
            this->pipeline->setUniform1i(baseName + ".lightType", 3);

            boundParameters++;
            boundCubemaps++;
            boundTextures += 6;
        }

        this->pipeline->setUniform1i("shadowParamCount", boundParameters);

        for (int i = 0; i < boundTextures && i < 16; i++) {
            std::string uniformName = "textures[" + std::to_string(i) + "]";
            this->pipeline->setUniform1i(uniformName, i);
        }
    }

    if (std::find(program.capabilities.begin(),
                  program.capabilities.end(),
                  ShaderCapability::EnvironmentMapping) !=
        program.capabilities.end()) {
        Window *window = Window::mainWindow;
        Scene *scene = window->getCurrentScene();
        if (scene->skybox != nullptr) {
            this->pipeline->bindTextureCubemap(
                "skybox", scene->skybox->cubemap.id, boundTextures, id);
            boundTextures++;
        }
    }

    if (std::find(program.capabilities.begin(),
                  program.capabilities.end(),
                  ShaderCapability::Environment) !=
        program.capabilities.end()) {
        Window *window = Window::mainWindow;
        Scene *scene = window->getCurrentScene();
        this->pipeline->setUniform1f("environment.rimLightIntensity",
                                     scene->environment.rimLight.intensity);
        this->pipeline->setUniform3f("environment.rimLightColor",
                                     scene->environment.rimLight.color.r,
                                     scene->environment.rimLight.color.g,
                                     scene->environment.rimLight.color.b);
    }

    if (instancePass) {
        commandBuffer->bindPipeline(this->pipeline);
        drawInstanceBatches(commandBuffer, *instancePass);
        commandBuffer->unbindDrawingState();
        return;
    }
    if (lod != 0) {
        const auto &geometry = lodGeometry[lod - 1];
        commandBuffer->bindDrawingState(geometry.state);
        commandBuffer->bindPipeline(this->pipeline);
        commandBuffer->drawIndexed(geometry.indexCount, 1, 0, 0, 0, id);
        commandBuffer->unbindDrawingState();
        return;
    }

    if (!indices.empty()) {
        commandBuffer->bindDrawingState(vao);
        commandBuffer->bindPipeline(this->pipeline);
        if (!importedDrawRanges.empty() &&
            program.vertexShader.fromDefaultShaderType == AtlasVertexShader::Deferred) {
            const auto rows = glm::transpose(projection * view * model);
            uint32_t first = 0;
            uint32_t count = 0;
            std::vector<opal::IndexedDrawRange> ranges;
            const auto appendRange = [&] {
                if (count != 0)
                    ranges.push_back({first, count});
            };
            for (const auto &range : importedDrawRanges) {
                if (!intersectsClipBounds(rows, range.bounds))
                    continue;
                if (first + count != range.first) {
                    appendRange();
                    first = range.first;
                    count = 0;
                }
                count += range.count;
            }
            appendRange();
            commandBuffer->drawIndexedRanges(ranges, id);
        } else {
            commandBuffer->drawIndexed(indices.size(), 1, 0, 0, 0, id);
        }
        commandBuffer->unbindDrawingState();

        return;
    }
    commandBuffer->bindDrawingState(vao);
    commandBuffer->bindPipeline(this->pipeline);
    commandBuffer->draw(vertices.size(), 1, 0, 0, id);
    commandBuffer->unbindDrawingState();
}

void CoreObject::setViewMatrix(const glm::mat4 &view) {
    this->view = view;
    for (auto &component : components) {
        component->setViewMatrix(view);
    }
}

void CoreObject::setProjectionMatrix(const glm::mat4 &projection) {
    this->projection = projection;
    for (auto &component : components) {
        component->setProjectionMatrix(projection);
    }
}

CoreObject CoreObject::clone() const {
    CoreObject newObject = *this;

    newObject.vao = nullptr;
    newObject.vbo = nullptr;
    newObject.ebo = nullptr;
    newObject.shaderProgram = this->shaderProgram;
    newObject.pipeline = this->pipeline;

    newObject.initialize();

    return newObject;
}

void CoreObject::updateVertices() {
    if (vbo == nullptr || vertices.empty()) {
        throw std::runtime_error("Cannot update vertices: VBO not "
                                 "initialized or empty vertex list");
    }

    importedRenderBounds.reset();
    importedDrawRanges.clear();
    invalidateMeshDraws();
    vbo->bind();
    vbo->updateData(0, vertices.size() * sizeof(CoreVertex), vertices.data());
    vbo->unbind();
}

void CoreObject::update(Window &window) {
    for (auto &component : components) {
        component->update(window.getDeltaTime());
    }

    DebugTimer physicsTimer("Physics Update");

    updateModelMatrix();

    uint64_t physicsTime = physicsTimer.stop();
    TimingEventPacket physicsEvent{};
    physicsEvent.name = "Physics Update";
    physicsEvent.durationMs = static_cast<float>(physicsTime) / 1'000'000.0f;
    physicsEvent.subsystem = TimingEventSubsystem::Physics;
    physicsEvent.frameNumber =
        Window::mainWindow != nullptr && Window::mainWindow->device != nullptr
            ? Window::mainWindow->device->frameCount
            : 0;
    physicsEvent.send();
}

void CoreObject::makeEmissive(Scene *scene, Color emissionColor,
                              float intensity) {
    this->initialize();
    if (light != nullptr) {
        throw std::runtime_error("Object is already emissive");
    }
    light = std::make_shared<Light>();
    light->color = emissionColor;
    light->shineColor = emissionColor;
    light->intensity = intensity;
    light->position = this->position;
    light->distance = 10.0f;
    light->doesCastShadows = false;
    this->useDeferredRendering = false;

    this->material.albedo = emissionColor;
    this->material.emissiveColor = emissionColor;
    this->material.emissiveIntensity = intensity;

    for (auto &vertex : vertices) {
        vertex.color = emissionColor * intensity;
    }
    updateVertices();
    useColor = true;
    useTexture = false;

    this->renderOnlyColor();
    this->attachProgram(ShaderProgram::fromDefaultShaders(
        AtlasVertexShader::Color, AtlasFragmentShader::Color));

    scene->addLight(light.get());
}

void Instance::updateModelMatrix() {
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

void Instance::move(const Position3d &deltaPosition) {
    setPosition(position + deltaPosition);
}

void Instance::setPosition(const Position3d &newPosition) {
    position = newPosition;
    updateModelMatrix();
}

void Instance::setRotation(const Rotation3d &newRotation) {
    rotation = newRotation;
    updateModelMatrix();
}

void Instance::rotate(const Rotation3d &deltaRotation) {
    setRotation(rotation + deltaRotation);
}

void Instance::setScale(const Scale3d &newScale) {
    scale = newScale;
    updateModelMatrix();
}

void Instance::scaleBy(const Scale3d &deltaScale) {
    setScale(Scale3d(scale.x * deltaScale.x, scale.y * deltaScale.y,
                     scale.z * deltaScale.z));
}

void Subdivision::init() {
    CoreObject *object = dynamic_cast<CoreObject *>(this->object);
    if (object != nullptr && !hasSourceMesh) {
        sourceVertices = object->vertices;
        sourceIndices = object->indices;
        hasSourceMesh = true;
    }
    subdivide();
}

void Subdivision::subdivide() {
    CoreObject *object = dynamic_cast<CoreObject *>(this->object);

    if (!object)
        return;

    if (!hasSourceMesh) {
        sourceVertices = object->vertices;
        sourceIndices = object->indices;
        hasSourceMesh = true;
    } else {
        object->vertices = sourceVertices;
        object->indices = sourceIndices;
    }

    if (levels == 0)
        return;

    for (unsigned int i = 0; i < levels; ++i) {
        switch (scheme) {
        case SubdivisionScheme::Simple:
            subdivideSimple(object);
            break;

        case SubdivisionScheme::Loop:
            subdivideLoop(object);
            break;
        }
    }
}

CoreVertex atlas::interpolateVertex(const CoreVertex &a, const CoreVertex &b) {
    CoreVertex result;

    result.position = (a.position + b.position) * 0.5f;

    result.color = (a.color + b.color) * 0.5f;

    result.textureCoordinate = {
        (a.textureCoordinate[0] + b.textureCoordinate[0]) * 0.5f,
        (a.textureCoordinate[1] + b.textureCoordinate[1]) * 0.5f,
    };

    result.normal = (a.normal + b.normal).normalized();
    result.tangent = (a.tangent + b.tangent).normalized();
    result.bitangent = (a.bitangent + b.bitangent).normalized();
    result.normalAndPbrUvOffset =
        (a.normalAndPbrUvOffset + b.normalAndPbrUvOffset) * 0.5f;
    result.aoUvOffset = (a.aoUvOffset + b.aoUvOffset) * 0.5f;

    return result;
}

void Subdivision::subdivideSimple(CoreObject *object) {
    if (!object)
        return;

    if (object->indices.empty())
        return;

    if (object->indices.size() % 3 != 0)
        throw std::runtime_error("Subdivision requires a triangle mesh");

    const auto oldVertices = object->vertices;
    const auto oldIndices = object->indices;

    std::vector<CoreVertex> newVertices = oldVertices;
    std::vector<Index> newIndices;

    newIndices.reserve(oldIndices.size() * 4);

    std::unordered_map<Edge, Index, EdgeHash> midpointCache;

    auto midpoint = [&](Index a, Index b) -> Index {
        Edge edge(a, b);

        auto it = midpointCache.find(edge);
        if (it != midpointCache.end()) {
            return it->second;
        }

        if (a >= oldVertices.size() || b >= oldVertices.size()) {
            throw std::runtime_error(
                "Subdivision encountered invalid vertex index");
        }

        CoreVertex vertex =
            atlas::interpolateVertex(oldVertices[a], oldVertices[b]);

        Index index = static_cast<Index>(newVertices.size());

        newVertices.push_back(vertex);

        midpointCache.emplace(edge, index);

        return index;
    };

    for (size_t i = 0; i < oldIndices.size(); i += 3) {
        Index a = oldIndices[i + 0];
        Index b = oldIndices[i + 1];
        Index c = oldIndices[i + 2];

        Index ab = midpoint(a, b);
        Index bc = midpoint(b, c);
        Index ca = midpoint(c, a);

        newIndices.insert(newIndices.end(), {
                                                a,
                                                ab,
                                                ca,
                                                ab,
                                                b,
                                                bc,
                                                ca,
                                                bc,
                                                c,
                                                ab,
                                                bc,
                                                ca,
                                            });
    }

    object->vertices = std::move(newVertices);
    object->indices = std::move(newIndices);
}

void Subdivision::subdivideLoop(CoreObject *object) {
    if (!object || object->indices.empty())
        return;

    if (object->indices.size() % 3 != 0) {
        throw std::runtime_error("Loop subdivision requires triangle geometry");
    }

    const auto oldVertices = object->vertices;
    const auto oldIndices = object->indices;

    struct EdgeData {
        Index a;
        Index b;
        std::vector<Index> oppositeVertices;
    };

    std::unordered_map<Edge, EdgeData, EdgeHash> edges;

    std::vector<std::unordered_set<Index>> neighbors(oldVertices.size());

    auto addEdge = [&](Index a, Index b, Index opposite) {
        Edge key(a, b);

        auto it = edges.find(key);

        if (it == edges.end()) {
            EdgeData data{key.a, key.b, {}};

            data.oppositeVertices.push_back(opposite);

            edges.emplace(key, std::move(data));
        } else {
            it->second.oppositeVertices.push_back(opposite);
        }
    };

    for (size_t i = 0; i < oldIndices.size(); i += 3) {
        Index a = oldIndices[i + 0];
        Index b = oldIndices[i + 1];
        Index c = oldIndices[i + 2];

        if (a >= oldVertices.size() || b >= oldVertices.size() ||
            c >= oldVertices.size()) {
            throw std::runtime_error(
                "Loop subdivision encountered invalid index");
        }

        neighbors[a].insert(b);
        neighbors[a].insert(c);

        neighbors[b].insert(a);
        neighbors[b].insert(c);

        neighbors[c].insert(a);
        neighbors[c].insert(b);

        addEdge(a, b, c);
        addEdge(b, c, a);
        addEdge(c, a, b);
    }

    std::vector<std::vector<Index>> boundaryNeighbors(oldVertices.size());

    for (const auto &[edge, data] : edges) {
        if (data.oppositeVertices.size() == 1) {
            boundaryNeighbors[data.a].push_back(data.b);
            boundaryNeighbors[data.b].push_back(data.a);
        }
    }

    std::vector<CoreVertex> newVertices = oldVertices;

    for (Index i = 0; i < oldVertices.size(); ++i) {
        if (boundaryNeighbors[i].size() == 2) {
            Index a = boundaryNeighbors[i][0];
            Index b = boundaryNeighbors[i][1];

            newVertices[i].position = oldVertices[i].position * 0.75f +
                                      oldVertices[a].position * 0.125f +
                                      oldVertices[b].position * 0.125f;

            continue;
        }

        const size_t n = neighbors[i].size();

        if (n == 0)
            continue;

        const double beta =
            n == 3 ? 3.0 / 16.0 : 3.0 / (8.0 * static_cast<double>(n));

        Position3d position =
            oldVertices[i].position * (1.0 - (beta * static_cast<double>(n)));

        for (Index neighbor : neighbors[i]) {
            position += oldVertices[neighbor].position * beta;
        }

        newVertices[i].position = position;
    }

    std::unordered_map<Edge, Index, EdgeHash> edgeVertexIndices;

    for (const auto &[edge, data] : edges) {
        CoreVertex vertex =
            atlas::interpolateVertex(oldVertices[data.a], oldVertices[data.b]);

        if (data.oppositeVertices.size() == 1) {
            vertex.position =
                (oldVertices[data.a].position + oldVertices[data.b].position) *
                0.5f;
        } else if (data.oppositeVertices.size() == 2) {

            Index c = data.oppositeVertices[0];
            Index d = data.oppositeVertices[1];

            vertex.position = oldVertices[data.a].position * 0.375f +
                              oldVertices[data.b].position * 0.375f +
                              oldVertices[c].position * 0.125f +
                              oldVertices[d].position * 0.125f;

        } else {
            vertex.position =
                (oldVertices[data.a].position + oldVertices[data.b].position) *
                0.5f;
        }

        Index newIndex = static_cast<Index>(newVertices.size());

        newVertices.push_back(vertex);

        edgeVertexIndices.emplace(edge, newIndex);
    }

    std::vector<Index> newIndices;
    newIndices.reserve(oldIndices.size() * 4);

    for (size_t i = 0; i < oldIndices.size(); i += 3) {
        Index a = oldIndices[i + 0];
        Index b = oldIndices[i + 1];
        Index c = oldIndices[i + 2];

        Index ab = edgeVertexIndices.at(Edge(a, b));

        Index bc = edgeVertexIndices.at(Edge(b, c));

        Index ca = edgeVertexIndices.at(Edge(c, a));

        newIndices.insert(newIndices.end(), {
                                                a,
                                                ab,
                                                ca,
                                                ab,
                                                b,
                                                bc,
                                                ca,
                                                bc,
                                                c,
                                                ab,
                                                bc,
                                                ca,
                                            });
    }

    object->vertices = std::move(newVertices);
    object->indices = std::move(newIndices);
}
