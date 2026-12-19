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

inline float lattice(int x, int z) {
    unsigned h = static_cast<unsigned>(x) * 374761393u + static_cast<unsigned>(z) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xffffu) / 65535.f;
}

inline float noise(float x, float z) {
    const float fx = std::floor(x);
    const float fz = std::floor(z);
    const int ix = static_cast<int>(fx);
    const int iz = static_cast<int>(fz);
    float u = x - fx;
    float v = z - fz;
    u = u * u * u * (u * (u * 6.f - 15.f) + 10.f);
    v = v * v * v * (v * (v * 6.f - 15.f) + 10.f);
    const float a = lattice(ix, iz);
    const float b = lattice(ix + 1, iz);
    const float c = lattice(ix, iz + 1);
    const float d = lattice(ix + 1, iz + 1);
    return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
}

inline float hills(float x, float z) {
    const float wx = x + 90.f * noise(x * .0031f + 11.3f, z * .0031f);
    const float wz = z + 90.f * noise(x * .0031f, z * .0031f + 7.9f);
    float sum = 0.f;
    float amplitude = .5f;
    float frequency = .0042f;
    for (int octave = 0; octave < 6; ++octave) {
        sum += amplitude * noise(wx * frequency, wz * frequency);
        frequency *= 2.03f;
        amplitude *= .47f;
    }
    return sum;
}

inline float elevation(float x, float z) {
    const float east = std::abs(x - channel(z));
    const float west = std::abs(x - brook(z));
    const float d = std::min(east, west);
    const float shoreline = .21f * std::sin(.64f * z + .86f * x) +
                            .16f * std::cos(1.37f * z - .48f * x);
    const float erosion = .46f * (noise(x * .33f, z * .33f) - .5f) +
                          .22f * (noise(x * .73f, z * .73f) - .5f);
    const float bank = std::clamp(east < west ? (d - 4.f + shoreline) / 8.f
                                               : (d - .24f + shoreline + erosion) / 3.91f,
                                  0.f, 1.f);
    const float ridge = std::max(d - 55.f, 0.f);
    const float bed = .29f * std::sin(x * 1.4f + z * .7f) + .18f * std::cos(z * 1.7f);
    const float shallows = (1.f - bank) * (1.f - bank) * (east < west ? 1.02f + bed : 1.49f + .56f * bed);
    return -2.f + shallows + bank * bank * (3.f - 2.f * bank) *
                      (3.4f + .46f * std::sin(x * .21f + z * .09f) +
                       .32f * std::cos(z * .17f) +
                       .11f * std::min(d, 85.f) *
                           (1.f + std::sin(x * .043f) * std::cos(z * .037f)) +
                       std::min(ridge, 260.f) * .27f +
                       std::clamp(ridge / 170.f, 0.f, 1.f) * std::clamp(ridge / 170.f, 0.f, 1.f) *
                           (230.f * hills(x, z) - 40.f));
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
