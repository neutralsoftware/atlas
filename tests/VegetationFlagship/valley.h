#pragma once
#include <algorithm>
#include <cmath>

namespace valley {
inline float channel(float z) {
    return 32.f * std::sin(z * .023f) + 9.f * std::sin(z * .061f);
}

inline float brook(float z) { return -135.f - .75f * channel(-z); }

inline float canopy(float x, float z) {
    float cover = .50f + .29f * std::sin(.043f * x + .023f * z) +
                  .27f * std::cos(.052f * z - .031f * x) +
                  .14f * std::sin(.13f * x - .091f * z) +
                  .07f * std::cos(.22f * x + .18f * z);
    float t = std::clamp((cover - .24f) * 2.65f, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

inline float elevation(float x, float z) {
    const float east = std::abs(x - channel(z));
    const float west = std::abs(x - brook(z));
    const float d = std::min(east, west);
    const float shoreline = .21f * std::sin(.64f * z + .86f * x) +
                            .16f * std::cos(1.37f * z - .48f * x);
    const float bank = std::clamp(east < west ? (d - 4.f + shoreline) / 8.f
                                               : (d - .24f + shoreline) / 3.91f,
                                  0.f, 1.f);
    const float ridge = std::max(d - 55.f, 0.f);
    const float bed = .29f * std::sin(x * 1.4f + z * .7f) + .18f * std::cos(z * 1.7f);
    const float shallows = (1.f - bank) * (1.f - bank) * (east < west ? 1.02f + bed : 1.49f + .56f * bed);
    return -2.f + shallows + bank * bank * (3.f - 2.f * bank) *
                      (3.4f + .46f * std::sin(x * .21f + z * .09f) +
                       .32f * std::cos(z * .17f) +
                       .11f * std::min(d, 85.f) *
                           (1.f + std::sin(x * .043f) * std::cos(z * .037f)) +
                       ridge * (.32f + .12f * std::sin(z * .011f + x * .012f) +
                                .056f * std::cos(z * .031f - x * .019f)) +
                       std::min(ridge, 300.f) *
                           (.034f * std::sin(.077f * x + .014f * z) *
                                std::cos(z * .051f) +
                            .012f * std::cos(.14f * z - .092f * x) +
                            .006f * std::sin(.24f * x + .19f * z)));
}

struct Flight {
    float x, y, z, lift;
};

inline Flight flight(float elapsed) {
    const float z = 50.f - 3.5f * elapsed;
    const float x = channel(z) + 14.f + 2.f * std::sin(.18f * elapsed);
    const float lift = 12.f * (1.f - std::cos(.14f * elapsed));
    return {x, elevation(x, z) + 1.15f + lift, z, lift};
}
}
