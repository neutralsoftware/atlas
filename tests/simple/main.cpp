#include <atlas/window.h>
#include <exception>
#include <iostream>

class TestScene : public Scene {
  public:
    void initialize(Window &window) override {
        camera.position = {0.0, 1.5, 5.0};
        camera.target = {0.0, 0.0, 0.0};
        window.setCamera(&camera);
        cube = createBox({1.5, 1.5, 1.5}, Color::fromHex(0x579AFF));
        cube.material.roughness = 0.45f;
        window.addObject(&cube);
        sunlight.direction = Magnitude3d{-0.5, -1.0, -0.5}.normalized();
        sunlight.intensity = 3.0f;
        addDirectionalLight(&sunlight);
        setAmbientIntensity(0.8f);
    }

    void update(Window &window) override {
        const float dt = window.getDeltaTime();
        cube.rotate({15.0f * dt, 45.0f * dt, 0.0f});
    }

  private:
    Camera camera;
    CoreObject cube;
    DirectionalLight sunlight;
};

int main() {
    try {
        WindowConfiguration configuration;
        configuration.title = "Atlas native C++ test";
        configuration.width = 1280;
        configuration.height = 720;
        configuration.mouseCaptured = false;
        Window window(configuration);
        TestScene scene;
        window.setScene(&scene);
        window.run();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
