//
// Created by maxvdec on 6/12/2026.
//

#include "atlas/window.h"

class MainScene : public Scene {
    Camera camera;
    CoreObject sphere1;
    CoreObject sphere2;
    CoreObject sphere3;
    bool doesUpdate = true;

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
        window.setCamera(&camera);

        atmosphere.enable();
        atmosphere.cycle = false;
        atmosphere.useGlobalLight();
        atmosphere.castShadowsFromSunlight(1024);
        Environment environment = getEnvironment();
        environment.globalClouds.enabled = true;
        environment.globalClouds.wind = Magnitude3d(100.0, 0.0, 0.0);
        environment.fog.intensity = 0.006f;
        environment.fog.color = Color(0.35f, 0.44f, 0.55f);
        environment.volumetricLighting.enabled = true;
        setEnvironment(std::move(environment));
        atmosphere.secondsPerHour = 12.0f;
        atmosphere.secondsPerHour = 3.0f;

        sphere1 = createSphere(0.5f);
        sphere1.material.metallic = 0.0f;
        sphere1.material.roughness = 1.0f;
        sphere1.material.albedo = Color(0.18f, 0.18f, 0.18f);
        window.addObject(&sphere1);

        sphere2 = createSphere(0.5f);
        sphere2.move({1.0f, 0.0f, 0.0f});
        sphere2.material.albedo = Color(0.95f, 0.95f, 0.95f);
        sphere2.material.metallic = 1.0f;
        sphere2.material.roughness = 0.02f;
        window.addObject(&sphere2);

        sphere3 = createSphere(0.5f);
        sphere3.move({-1.0f, 0.0f, 0.0f});
        sphere3.material.albedo = Color(0.5f, 0.5f, 0.5f);
        sphere3.material.metallic = 0.0f;
        sphere3.material.roughness = 0.5f;
        window.addObject(&sphere3);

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