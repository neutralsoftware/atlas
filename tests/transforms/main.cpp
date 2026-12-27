#include <atlas/object.h>
#include <cmath>
#include <iostream>

int main() {
    CoreObject object;
    Instance &instance = object.createInstance();
    object.setPosition({1.0, 2.0, 3.0});
    object.move({2.0, -1.0, 0.5});
    object.setRotation({0.0f, 30.0f, 0.0f});
    object.rotate({0.0f, 15.0f, 0.0f});
    object.setScale({2.0, 3.0, 4.0});

    const auto position = object.getPosition();
    const auto rotation = object.getRotation();
    const glm::vec4 point =
        instance.getModelMatrix() * glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
    const auto near = [](double actual, double expected) {
        return std::isfinite(actual) && std::abs(actual - expected) < 0.0001;
    };
    const double offset = std::sqrt(2.0);
    if (!near(position.x, 3.0) || !near(position.y, 1.0) ||
        !near(position.z, 3.5) || !near(rotation.yaw, 45.0) ||
        !near(point.x, 3.0 + offset) || !near(point.y, 1.0) ||
        !near(point.z, 3.5 - offset)) {
        std::cerr << "CoreObject transform check failed\n";
        return 1;
    }
    std::cout << "CoreObject move, rotate and scale passed\n";
}
