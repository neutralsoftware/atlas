#pragma once
#include <algorithm>
#include <cmath>

namespace valley {
inline float channel(float z) {
    return 32.f * std::sin(z * .023f) + 9.f * std::sin(z * .061f);
}

inline float elevation(float x, float z) {
    const float d = std::min(std::abs(x - channel(z)),
                             std::abs(x + 135.f + channel(-z) * .75f));
    const float bank = std::clamp((d - 4.f) / 8.f, 0.f, 1.f);
    const float ridge = std::max(d - 55.f, 0.f);
    return -2.f + bank * bank * (3.f - 2.f * bank) *
        (3.4f + .46f * std::sin(x*.21f + z*.09f) + .32f * std::cos(z*.17f)
         + .11f * d * (1.f + std::sin(x*.043f)*std::cos(z*.037f))
         + ridge * (.37f + .18f*std::sin(z*.015f + x*.023f)
                   + .11f*std::cos(z*.044f - x*.032f)));
}

struct Flight {
    float x, y, z, lift;
};

inline Flight flight(float elapsed) {
    const float z = 50.f - 3.5f * elapsed;
    const float x = channel(z) + 14.f + 2.f*std::sin(.18f*elapsed);
    const float lift = 12.f * (1.f - std::cos(.14f*elapsed));
    return {x, elevation(x,z) + 1.15f + lift, z, lift};
}
}
