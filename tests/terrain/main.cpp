//
// Created by maxvdec on 6/12/2026.
//

#include "atlas/window.h"
#include "aurora/terrain.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <numbers>
#include <string_view>

#ifndef BEZEL_NATIVE

#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>

class MainScene : public Scene {
    using Clock = std::chrono::steady_clock;

    static constexpr float collisionRadius = 64.0f;
    static constexpr float eyeHeight = 1.65f;
    static constexpr float capsuleRadius = 0.35f;
    static constexpr float halfCylinderHeight = 0.55f;
    static constexpr float movementStep = 1.0f / 120.0f;
    static constexpr float walkSpeed = 1.85f;
    static constexpr float runSpeed = 4.25f;

    Camera camera;
    Terrain terrain;
    Position3d spawn;
    Model grassClump;
    bool flyAround = false;
    bool mouseCaptured = true;
    JPH::TempAllocatorMalloc characterScratch;
    std::unique_ptr<JPH::CharacterVirtual> character;
    Clock::time_point importStarted;
    float movementAccumulator = 0.0f;
    float jumpBuffer = 0.0f;
    float cameraHeight = 0.0f;
    float stridePhase = 0.0f;
    float bobAmount = 0.0f;
    glm::vec3 previousFeet{0.0f};

    glm::vec3 feetPosition() const {
        const auto feet = character->GetPosition();
        return {static_cast<float>(feet.GetX()),
                static_cast<float>(feet.GetY()),
                static_cast<float>(feet.GetZ())};
    }

    void resetCameraMotion() {
        movementAccumulator = 0.0f;
        jumpBuffer = 0.0f;
        stridePhase = 0.0f;
        bobAmount = 0.0f;
        previousFeet = feetPosition();
        cameraHeight = previousFeet.y + eyeHeight;
        camera.setPositionKeepingOrientation(
            {previousFeet.x, cameraHeight, previousFeet.z});
    }

    void startWalking(Window &window) {
        JPH::CharacterVirtualSettings settings;
        settings.mShape = new JPH::RotatedTranslatedShape(
            JPH::Vec3(0.0f, halfCylinderHeight + capsuleRadius, 0.0f),
            JPH::Quat::sIdentity(),
            new JPH::CapsuleShape(halfCylinderHeight, capsuleRadius));
        settings.mMaxSlopeAngle = glm::radians(48.0f);
        settings.mSupportingVolume =
            JPH::Plane(JPH::Vec3::sAxisY(), -capsuleRadius);

        character = std::make_unique<JPH::CharacterVirtual>(
            &settings, JPH::RVec3(spawn.x, spawn.y, spawn.z),
            JPH::Quat::sIdentity(), &window.physicsWorld->physicsSystem);
        resetCameraMotion();
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                Clock::now() - importStarted);
        std::cout << "Terrain reached first simulation update after "
                  << elapsed.count() << " ms\n";
    }

  public:
    void update(Window &window) override {
        if (!character)
            startWalking(window);

        if (window.isKeyPressed(Key::Escape)) {
            window.releaseMouse();
            mouseCaptured = false;
        } else if (window.isKeyPressed(Key::Enter)) {
            window.captureMouse();
            mouseCaptured = true;
        }

        if (window.isKeyPressed(Key::R) || feetPosition().y < -30.0f) {
            character->SetPosition(JPH::RVec3(spawn.x, spawn.y, spawn.z));
            character->SetLinearVelocity(JPH::Vec3::sZero());
            terrain.setCollisionFocus(spawn, collisionRadius);
            flyAround = false;
            resetCameraMotion();
        } else if (mouseCaptured && window.isKeyPressed(Key::F)) {
            flyAround = !flyAround;
            if (!flyAround)
                resetCameraMotion();
        } else if (window.isKeyPressed(Key::P)) {
            std::cout << feetPosition().x << ", " << feetPosition().y << ", "
                      << feetPosition().z << std::endl;
        } else if (window.isKeyPressed(Key::T)) {
            std::cout << window.getFramesPerSecond() << std::endl;
        }
        if (flyAround) {
            if (mouseCaptured)
                camera.update(window);
            return;
        }

        const float dt = std::clamp(window.getDeltaTime(), 0.0f, 0.1f);
        const auto look = camera.getFrontVector().toGlm();
        const auto forward = glm::normalize(glm::vec2(look.x, look.z));
        const glm::vec2 right(-forward.y, forward.x);
        glm::vec2 desired(0.0f);
        if (mouseCaptured) {
            desired = forward * static_cast<float>(window.isKeyActive(Key::W) -
                                                   window.isKeyActive(Key::S)) +
                      right * static_cast<float>(window.isKeyActive(Key::D) -
                                                 window.isKeyActive(Key::A));
            if (glm::dot(desired, desired) > 0.0f)
                desired =
                    glm::normalize(desired) *
                    (window.isKeyActive(Key::LeftShift) ? runSpeed : walkSpeed);
            if (window.isKeyPressed(Key::Space))
                jumpBuffer = 0.12f;
        }

        auto &physics = window.physicsWorld->physicsSystem;
        const auto gravity = physics.GetGravity();
        constexpr auto playerLayer = bezel::jolt::layers::MOVING;
        JPH::CharacterVirtual::ExtendedUpdateSettings stepSettings;
        stepSettings.mWalkStairsStepUp = JPH::Vec3(0.0f, 0.28f, 0.0f);
        stepSettings.mStickToFloorStepDown = JPH::Vec3(0.0f, -0.32f, 0.0f);
        movementAccumulator += dt;
        while (movementAccumulator >= movementStep) {
            previousFeet = feetPosition();
            const auto velocity = character->GetLinearVelocity();
            const bool grounded =
                character->GetGroundState() ==
                    JPH::CharacterVirtual::EGroundState::OnGround &&
                velocity.GetY() <= character->GetGroundVelocity().GetY() + 0.1f;
            const auto supportVelocity =
                grounded ? character->GetGroundVelocity() : JPH::Vec3::sZero();
            glm::vec2 horizontal(velocity.GetX() - supportVelocity.GetX(),
                                 velocity.GetZ() - supportVelocity.GetZ());
            if (grounded || glm::dot(desired, desired) > 0.0f) {
                const auto change = desired - horizontal;
                const float rate =
                    grounded
                        ? (glm::dot(desired, desired) > 0.0f ? 12.0f : 16.0f)
                        : 2.8f;
                horizontal +=
                    change *
                    std::min(1.0f, rate * movementStep /
                                       std::max(glm::length(change), 0.0001f));
            }

            float vertical = grounded ? 0.0f : velocity.GetY();
            if (grounded && jumpBuffer > 0.0f) {
                vertical = 4.1f;
                jumpBuffer = 0.0f;
            }
            character->SetLinearVelocity(
                JPH::Vec3(horizontal.x, vertical, horizontal.y) +
                supportVelocity + gravity * movementStep);
            character->ExtendedUpdate(
                movementStep, gravity, stepSettings,
                physics.GetDefaultBroadPhaseLayerFilter(playerLayer),
                physics.GetDefaultLayerFilter(playerLayer), {}, {},
                characterScratch);
            movementAccumulator -= movementStep;
            jumpBuffer = std::max(0.0f, jumpBuffer - movementStep);
        }

        const auto feet = feetPosition();
        terrain.setCollisionFocus(Position3d{feet.x, feet.y, feet.z},
                                  collisionRadius);
        const auto pose =
            glm::mix(previousFeet, feet, movementAccumulator / movementStep);
        const auto velocity = character->GetLinearVelocity();
        const float speed =
            glm::length(glm::vec2(velocity.GetX(), velocity.GetZ()));
        const float motion =
            character->GetGroundState() ==
                    JPH::CharacterVirtual::EGroundState::OnGround
                ? std::min(speed / walkSpeed, 1.0f)
                : 0.0f;
        constexpr float revolution = 2.0f * std::numbers::pi_v<float>;
        stridePhase = std::fmod(stridePhase + speed * dt * revolution / 0.90f,
                                revolution);
        bobAmount = glm::mix(bobAmount, motion, 1.0f - std::exp(-dt * 14.0f));
        cameraHeight = glm::mix(cameraHeight, pose.y + eyeHeight,
                                1.0f - std::exp(-dt * 24.0f));
        camera.setPositionKeepingOrientation(
            {pose.x, cameraHeight + std::sin(stridePhase) * bobAmount * 0.026f,
             pose.z});
    }

    void onMouseMove(Window &window, Movement2d movement) override {
        if (mouseCaptured)
            camera.updateLook(window, movement);
    }

    std::vector<Texture> getGroundTextures() {
        std::vector<std::tuple<std::string, TextureType>> pathsAndType = {
            std::make_tuple("textures/groundDiffuse.png", TextureType::Color),
            std::make_tuple("textures/groundAO.png", TextureType::AO),
            std::make_tuple("textures/groundNormalGL.png", TextureType::Normal),
            std::make_tuple("textures/groundDisplacement.png",
                            TextureType::Parallax),
            std::make_tuple("textures/groundRoughness.png",
                            TextureType::Roughness),
        };

        std::vector<Texture> textures;

        for (auto element : pathsAndType) {
            const auto resource = Workspace::get().createResource(
                std::get<0>(element), std::get<0>(element),
                ResourceType::Image);
            textures.push_back(
                Texture::fromResource(resource, std::get<1>(element)));
        }

        return textures;
    }

    void initialize(Window &window) override {
        Workspace::get().setRootPath(std::string(TEST_PATH) + "/resources");
        const auto heightmap = Workspace::get().createResource(
            "terrain/hillsHeightmap.png", "Heightmap", ResourceType::Heightmap);

        camera.movementSpeed = 10.0;

        importStarted = Clock::now();
        auto data =
            TerrainData::fromHeightmap(heightmap, 0.0f, 1800.0f, {8.0f, 8.0f});
        const auto importTime =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                Clock::now() - importStarted);
        std::cout << "Heightmap " << data->getWidth() << " x "
                  << data->getHeight() << " decoded and imported in "
                  << importTime.count() << " ms\n";

        terrain = Terrain(data);
        terrain.lodDistance = 160.0f;
        terrain.renderDistance = 0.0f;

        auto layers = Terrain::defaultBiomes();
        auto textures = getGroundTextures();
        for (const auto &texture : textures)
            layers[0].attachTexture(texture);
        layers[0].color = Color{0.50f, 1.0f, 0.68f, 1.0f};
        layers[0].textureSize = 12.0f;
        layers[1].color = Color{0.53f, 0.49f, 0.44f, 1.0f};
        layers[1].minSlope = 0.17f;
        layers[1].slopeBlend = 0.12f;
        layers[1].textureSize = 26.0f;
        layers[1].material.roughness = 0.94f;
        layers[2].minHeight = 1070.0f;
        layers[2].heightBlend = 165.0f;
        layers[2].maxSlope = 0.44f;
        layers[2].material.roughness = 0.7f;
        for (const auto &layer : layers)
            terrain.addBiome(layer);

        spawn =
            data->getSamplePosition(345, 205) + Position3d{0.0f, 0.08f, 0.0f};
        terrain.setCollisionFocus(spawn, collisionRadius);
        window.addObject(&terrain);

        camera.setPosition(spawn + Position3d{0.0f, eyeHeight, 0.0f});
        const float heading = glm::radians(195.0f);
        const float pitch = glm::radians(21.0f);
        camera.lookAt(camera.position + Position3d{std::cos(heading),
                                                   std::tan(pitch),
                                                   std::sin(heading)});
        camera.fov = 70.0f;
        camera.nearClip = 0.25f;
        camera.farClip = 6500.0f;
        window.setCamera(&camera);

        atmosphere.enable();
        atmosphere.cycle = false;
        atmosphere.setTime(15.5f);
        atmosphere.useGlobalLight();
        atmosphere.castShadowsFromSunlight(4096);
        setUseAtmosphereSkybox(true);

        grassClump = Model();
        grassClump.fromResource(Workspace::get().createResource(
            "private/grassClump2.glb", "Grass Clump", ResourceType::Model));
        for (const auto &mesh : grassClump.getObjects()) {
            mesh->material.metallic = 0.0f;
            mesh->material.roughness = 0.85f;
            mesh->material.reflectivity = 0.0f;
            mesh->castsShadows = false;
            mesh->instances.reserve(150 * 150);
        }
        grassClump.setPosition(spawn + Position3d{0.0f, 0.0f, 0.0f});
        grassClump.setScale({0.07f, 0.07f, 0.07f});
        grassClump.setLodDistances(12.0f, 28.0f, 64.0f);
        const auto terrainExtent = data->getExtent();
        const auto spacing = data->getSpacing();
        for (int x = 0; x < 150; x++) {
            for (int z = 0; z < 150; z++) {
                const float worldX = spawn.x + static_cast<float>(x - 75) * 2.0f;
                const float worldZ = spawn.z + static_cast<float>(z - 75) * 2.0f;
                const float sampleX = (worldX + terrainExtent.width * 0.5f) / spacing.x;
                const float sampleZ = (worldZ + terrainExtent.height * 0.5f) / spacing.y;
                if (sampleX < 0.0f || sampleX >= data->getWidth() - 1 ||
                    sampleZ < 0.0f || sampleZ >= data->getHeight() - 1)
                    continue;
                const auto column = static_cast<uint32_t>(sampleX);
                const auto row = static_cast<uint32_t>(sampleZ);
                const float u = sampleX - column;
                const float v = sampleZ - row;
                const float b = data->getElevation(column + 1, row);
                const float c = data->getElevation(column, row + 1);
                const float height = u + v <= 1.0f
                    ? data->getElevation(column, row) * (1.0f - u - v) + b * u + c * v
                    : data->getElevation(column + 1, row + 1) * (u + v - 1.0f) +
                        b * (1.0f - v) + c * (1.0f - u);
                for (const auto &mesh : grassClump.getObjects()) {
                    auto &instance = mesh->instances.emplace_back();
                    instance.position = {worldX, height, worldZ};
                    instance.scale = grassClump.getScale();
                }
            }
        }
        window.addObject(&grassClump);

        const char *rendererSetting = std::getenv("ATLAS_TEST_RENDERER");
        const std::string_view renderer =
            rendererSetting ? rendererSetting : "deferred";
        window.useDeferredRendering();
        if (renderer == "ddgi") {
            window.enableGlobalIllumination();
            if (!window.usesGlobalIllumination)
                std::cerr
                    << "DDGI is unavailable on the selected graphics device.\n";
        } else if (renderer == "path") {
            window.enablePathTracing();
            if (window.usePathTracing)
                window.configurePathTracing(
                    1, 5, true, 96, photon::AllPathTracingFeatures, false);
            else
                std::cerr << window.getPathTracingError() << '\n';
        } else if (renderer != "deferred") {
            std::cerr
                << "ATLAS_TEST_RENDERER must be path, ddgi, or deferred.\n";
        }

        std::cout << "WASD walk, Shift sprint, Space jump, R restart, Esc "
                     "release mouse, Enter capture mouse, F toggle flight\n";
    }
};
#endif

int main() {
#ifdef BEZEL_NATIVE
    std::cerr << "The terrain walking test requires Bezel's Jolt backend.\n";
    return 1;
#else
    WindowConfiguration settings;
    settings.title = "Atlas Terrain Walk";
    settings.width = 1200;
    settings.height = 800;
    settings.mouseCaptured = true;

    Window window(settings);
    MainScene scene;
    window.setScene(&scene);
    window.run();
#endif
}
