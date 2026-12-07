//
// Created by maxvdec on 6/12/2026.
//

#include "atlas/window.h"
#include "aurora/terrain.h"

class MainScene : public Scene {
    Camera camera;
    bool doesUpdate = true;

    Terrain terrain;

  public:
    void update(Window &window) override {
        if (!doesUpdate)
            return;

        camera.update(window);
        if (window.isKeyPressed(Key::Escape)) {
            window.releaseMouse();
            doesUpdate = false;
        }
    }

    void onMouseMove(Window &window, Movement2d movement) override {
        if (!doesUpdate) {
            return;
        }

        camera.updateLook(window, movement);
    }

    void initialize(Window &window) override {
        camera = Camera();
        camera.setPosition({0.0, 1.0, -4.0});
        camera.lookAt({0.0, 1.0, 0.2});
        camera.farClip = 100;

        Workspace::get().setRootPath(std::string(TEST_PATH) + "/resources");

        Resource heightmapResource = Workspace::get().createResource(
            "terrain/heightmap.png", "Heightmap", ResourceType::Heightmap);

        terrain = Terrain(heightmapResource);
        terrain.move({0.0f, -20.0f, 0.0f});
        window.addObject(&terrain);

        atmosphere.enable();
        atmosphere.cycle = false;
        atmosphere.useGlobalLight();

        window.setCamera(&camera);
        this->setUseAtmosphereSkybox(true);
    }
};

int main() {
    WindowConfiguration settings;
    settings.title = "Atlas Atmosphere Test";
    settings.width = 1200;
    settings.height = 800;
    settings.mouseCaptured = true;

    Window window(settings);
    MainScene scene;
    window.setScene(&scene);
    window.useDeferredRendering();
    window.run();
};