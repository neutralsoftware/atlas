//
// Created by maxvdec on 6/12/2026.
//

#include "atlas/window.h"
#include "aurora/terrain.h"

#include <chrono>
#include <iostream>

#include "graphite/text.h"

#ifndef BEZEL_NATIVE

#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>

class MainScene : public Scene {
    using Clock = std::chrono::steady_clock;

    static constexpr float collisionRadius = 64.0f;
    static constexpr float eyeHeight = 1.65f;
    static constexpr float capsuleRadius = 0.35f;
    static constexpr float halfCylinderHeight = 0.55f;

    Camera camera;
    Terrain terrain;
    Position3d spawn;
    Text fpsText;
    bool flyAround = false;
    bool mouseCaptured = true;
    JPH::TempAllocatorMalloc characterScratch;
    std::unique_ptr<JPH::CharacterVirtual> character;
    Clock::time_point importStarted;

    void startWalking(Window &window) {
        JPH::CharacterVirtualSettings settings;
        settings.mShape = new JPH::RotatedTranslatedShape(
            JPH::Vec3(0.0f, halfCylinderHeight + capsuleRadius, 0.0f),
            JPH::Quat::sIdentity(),
            new JPH::CapsuleShape(halfCylinderHeight, capsuleRadius));
        settings.mSupportingVolume =
            JPH::Plane(JPH::Vec3::sAxisY(), -capsuleRadius);

        character = std::make_unique<JPH::CharacterVirtual>(
            &settings, JPH::RVec3(spawn.x, spawn.y, spawn.z),
            JPH::Quat::sIdentity(), &window.physicsWorld->physicsSystem);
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
        } else if (window.isKeyPressed(Key::F)) {
            flyAround = true;
        }

        if (flyAround) {
            camera.update(window);
            return;
        }

        const float dt = window.getDeltaTime();
        if (dt <= 0.0f)
            return;

        if (window.isKeyPressed(Key::R) ||
            character->GetPosition().GetY() < spawn.y - 100.0f) {
            character->SetPosition(JPH::RVec3(spawn.x, spawn.y, spawn.z));
            character->SetLinearVelocity(JPH::Vec3::sZero());
            terrain.setCollisionFocus(spawn, collisionRadius);
            camera.setPositionKeepingOrientation(
                spawn + Position3d{0.0f, eyeHeight, 0.0f});
            return;
        }

        auto forward = camera.target.toGlm() - camera.position.toGlm();
        forward.y = 0.0f;
        forward = glm::normalize(forward);
        const auto right = glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f));
        glm::vec3 move(0.0f);
        if (mouseCaptured) {
            move += forward * static_cast<float>(window.isKeyActive(Key::W) -
                                                 window.isKeyActive(Key::S));
            move += right * static_cast<float>(window.isKeyActive(Key::D) -
                                               window.isKeyActive(Key::A));
        }
        if (glm::dot(move, move) > 0.0f) {
            const float speed =
                window.isKeyActive(Key::LeftShift) ? 7.0f : 4.0f;
            move = glm::normalize(move) * speed;
        }

        const bool grounded = character->GetGroundState() ==
                              JPH::CharacterVirtual::EGroundState::OnGround;
        float vertical = character->GetLinearVelocity().GetY();
        if (grounded && vertical <= 0.0f)
            vertical =
                mouseCaptured && window.isKeyPressed(Key::Space) ? 5.0f : 0.0f;

        auto &physics = window.physicsWorld->physicsSystem;
        const auto gravity = physics.GetGravity();
        character->SetLinearVelocity(JPH::Vec3(move.x, vertical, move.z) +
                                     gravity * dt);
        constexpr auto playerLayer = bezel::jolt::layers::MOVING;
        character->ExtendedUpdate(
            dt, gravity, JPH::CharacterVirtual::ExtendedUpdateSettings{},
            physics.GetDefaultBroadPhaseLayerFilter(playerLayer),
            physics.GetDefaultLayerFilter(playerLayer), {}, {},
            characterScratch);

        const auto feet = character->GetPosition();
        const Position3d position{static_cast<float>(feet.GetX()),
                                  static_cast<float>(feet.GetY()),
                                  static_cast<float>(feet.GetZ())};
        terrain.setCollisionFocus(position, collisionRadius);
        camera.setPositionKeepingOrientation(position +
                                             Position3d{0.0f, eyeHeight, 0.0f});
    }

    void onMouseMove(Window &window, Movement2d movement) override {
        if (mouseCaptured)
            camera.updateLook(window, movement);
    }

    void initialize(Window &window) override {
        Workspace::get().setRootPath(std::string(TEST_PATH) + "/resources");
        const auto heightmap = Workspace::get().createResource(
            "terrain/alpsHeightmap.png", "Heightmap", ResourceType::Heightmap);

        importStarted = Clock::now();
        auto data = TerrainData::fromHeightmap(heightmap);
        const auto importTime =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                Clock::now() - importStarted);
        std::cout << "Heightmap " << data->getWidth() << " x "
                  << data->getHeight() << " decoded and imported in "
                  << importTime.count() << " ms\n";

        Resource fontResource = Workspace::get().createResource(
            "arial.ttf", "Arial", ResourceType::Font);
        Font font = Font::fromResource("Arial", fontResource, 12);
        fpsText = Text("Hello, World", font);
        window.addUIObject(&fpsText);

        terrain = Terrain(data);
        terrain.setPosition({0.0f, -20.0f, 0.0f});
        spawn = data->getSamplePosition(data->getWidth() / 2,
                                        data->getHeight() / 2) +
                terrain.getPosition() + Position3d{0.0f, 0.08f, 0.0f};
        terrain.setCollisionFocus(spawn, collisionRadius);
        window.addObject(&terrain);

        camera.setPosition(spawn + Position3d{0.0f, eyeHeight, 0.0f});
        camera.lookAt(camera.position + Position3d{0.0f, 0.0f, 1.0f});
        camera.farClip = 200.0f;
        window.setCamera(&camera);

        atmosphere.enable();
        atmosphere.cycle = false;
        atmosphere.useGlobalLight();
        setUseAtmosphereSkybox(true);

        std::cout << "WASD walk, Shift sprint, Space jump, R restart, Esc "
                     "release mouse, Enter capture mouse\n";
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
    window.useDeferredRendering();
    window.run();
#endif
}
