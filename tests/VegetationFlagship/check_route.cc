// Standalone CPU check. Sample both triangles of the two-metre elevation grid.
#include "valley.h"
#include <cstdio>

int main() {
    float clearance = 100.f;
    for (int i = 0; i <= 260 * 60; ++i) {
        const auto [x, y, z, lift] = valley::flight(i / 60.f);
        const float a = 2 * std::floor(x / 2), b = 2 * std::floor(z / 2);
        const float u = (x - a) / 2, v = (z - b) / 2;
        const auto h = valley::elevation;
        const float ground = u + v <= 1
            ? h(a,b)*(1-u-v) + h(a+2,b)*u + h(a,b+2)*v
            : h(a+2,b+2)*(u+v-1) + h(a+2,b)*(1-v) + h(a,b+2)*(1-u);
        if (!std::isfinite(y - ground) || h(valley::channel(z),z) >= 0 ||
            h(-135.f - .75f*valley::channel(-z),z) >= 0)
            return 1;
        clearance = std::min(clearance, y - ground);
    }
    std::printf("Minimum source terrain clearance %.3f m\n", clearance);
    return clearance > .2f ? 0 : 1;
}
