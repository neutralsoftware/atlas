#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>

namespace hero {

inline float hash(int x, int z) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(z) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float(h ^ (h >> 16)) / 4294967295.f;
}

inline float noise(float x, float z) {
    const float fx = std::floor(x), fz = std::floor(z);
    const int ix = int(fx), iz = int(fz);
    const float tx = x - fx, tz = z - fz;
    const float u = tx * tx * (3.f - 2.f * tx), v = tz * tz * (3.f - 2.f * tz);
    const float a = hash(ix, iz), b = hash(ix + 1, iz);
    const float c = hash(ix, iz + 1), d = hash(ix + 1, iz + 1);
    return 2.f * (a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v) - 1.f;
}

inline float fbm(glm::vec2 p, int octaves = 4) {
    float sum = 0.f, amplitude = .5f, norm = 0.f;
    for (int i = 0; i < octaves; ++i) {
        sum += amplitude * noise(p.x, p.y);
        norm += amplitude;
        p = glm::vec2(1.83f * p.x - 1.12f * p.y, 1.12f * p.x + 1.83f * p.y) + 17.3f;
        amplitude *= .5f;
    }
    return sum / norm;
}

inline float ridged(glm::vec2 p, int octaves = 5) {
    float sum = 0.f, amplitude = .5f, norm = 0.f;
    for (int i = 0; i < octaves; ++i) {
        sum += amplitude * (1.f - std::abs(noise(p.x, p.y)));
        norm += amplitude;
        p = glm::vec2(1.91f * p.x - 1.05f * p.y, 1.05f * p.x + 1.91f * p.y) + 31.7f;
        amplitude *= .52f;
    }
    return sum / norm;
}

inline float smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

inline glm::vec2 left(glm::vec2 forward) { return {forward.y, -forward.x}; }

inline float zone(glm::vec2 p, glm::vec2 center, float inner, float outer) {
    return 1.f - smooth(inner, outer, glm::distance(p, center));
}

inline float bump(glm::vec2 p, glm::vec2 center, glm::vec2 forward, glm::vec2 sigma) {
    const glm::vec2 d = p - center;
    const float u = glm::dot(d, forward), v = glm::dot(d, left(forward));
    return std::exp(-.5f * (u * u / (sigma.x * sigma.x) + v * v / (sigma.y * sigma.y)));
}

struct Set {
    glm::vec2 origin;
    glm::vec2 forward;
};

inline const Set hillside{{500.f, 500.f}, glm::normalize(glm::vec2(-.8f, -.6f))};
inline const Set brook{{450.f, -450.f}, glm::normalize(glm::vec2(-.92f, -.39f))};
inline const Set forest{{-420.f, -560.f}, glm::normalize(glm::vec2(-.85f, -.53f))};
inline const Set meadow{{150.f, 250.f}, glm::normalize(glm::vec2(-.77f, -.64f))};
inline const Set pasture{{-400.f, 210.f}, glm::normalize(glm::vec2(.65f, -.76f))};
inline const glm::vec2 summit{-1250.f, -300.f};

inline glm::vec2 local(const Set &set, glm::vec2 p) {
    const glm::vec2 d = p - set.origin;
    return {glm::dot(d, set.forward), glm::dot(d, left(set.forward))};
}

inline float meander(float s) {
    return 2.4f * std::sin(s * .062f) + 1.0f * std::sin(s * .14f);
}

inline float stream(glm::vec2 p) {
    const glm::vec2 q = local(brook, p);
    return std::abs(q.y - 1.6f - meander(q.x));
}

inline float streamReach(glm::vec2 p) {
    const float s = local(brook, p).x;
    return smooth(-90.f, -55.f, s) * (1.f - smooth(260.f, 310.f, s));
}

inline float hill(glm::vec2 p) {
    const glm::vec2 center = hillside.origin + left(hillside.forward) * 40.f + hillside.forward * 45.f;
    return 20.f * bump(p, center, hillside.forward, {95.f, 34.f});
}

inline float massif(glm::vec2 p) {
    const glm::vec2 axis = glm::normalize(glm::vec2(-.6f, .8f));
    const float body = bump(p, summit + axis * 260.f, axis, {760.f, 230.f});
    const float plateau = smooth(0.f, 1.f, std::pow(body, .55f));
    const float shape = .8f + .2f * ridged(p / 260.f);
    const float crags = 44.f * ridged(p / glm::vec2(36.f, 72.f) + 3.f) * smooth(.25f, .8f, body);
    return 300.f * plateau * shape + crags;
}

inline float hills(glm::vec2 p) {
    const float far = smooth(1150.f, 1480.f, std::max(std::abs(p.x), std::abs(p.y)));
    return 128.f * bump(p, {-150.f, 780.f}, {1.f, 0.f}, {300.f, 120.f}) +
           96.f * bump(p, {880.f, -180.f}, {0.f, 1.f}, {330.f, 150.f}) +
           150.f * bump(p, {-880.f, -760.f}, {.7f, .7f}, {260.f, 230.f}) +
           70.f * bump(p, {120.f, -900.f}, {1.f, 0.f}, {320.f, 110.f}) +
           far * (150.f + 70.f * fbm(p / 210.f, 3));
}

inline float elevation(float x, float z) {
    const glm::vec2 p(x, z);
    float y = 5.2f + 3.3f * fbm(p / 230.f, 3) + 1.1f * fbm(p / 47.f, 3) + .22f * fbm(p / 7.f, 2);
    y += hills(p) * (.8f + .2f * fbm(p / 90.f, 3)) + massif(p) + hill(p);
    const glm::vec2 m = local(meadow, p);
    y += zone(p, meadow.origin, 40.f, 160.f) * 5.f * std::tanh(-m.y / 28.f);
    y += zone(p, forest.origin, 80.f, 220.f) * 1.1f * fbm(p / 16.f, 3);
    const glm::vec2 field = local(pasture, p);
    const float rolls = 5.4f * std::sin(field.x * .043f + field.y * .019f + 1.65f) +
                        2.6f * std::sin(field.x * .095f - field.y * .062f + .7f) +
                        4.6f * fbm(p / 38.f, 3) +
                        1.8f * fbm(p / 14.f, 3) - .079f * field.y;
    y += zone(p, pasture.origin, 155.f, 275.f) * (13.f + rolls);
    const float reach = streamReach(p);
    const float lowland = reach * (1.f - smooth(28.f, 110.f, stream(p)));
    y = glm::mix(y, .62f + .22f * fbm(p / 11.f, 3) + .12f * smooth(3.f, 14.f, stream(p)), lowland);
    const float w = stream(p);
    const float bed = -.78f + .2f * fbm(p / 3.f, 2);
    const float channel = glm::mix(bed, y, smooth(.5f, 2.f, w));
    return glm::mix(y, channel, reach);
}

inline float slope(float x, float z) {
    const float dx = elevation(x + 1.f, z) - elevation(x - 1.f, z);
    const float dz = elevation(x, z + 1.f) - elevation(x, z - 1.f);
    return .5f * std::sqrt(dx * dx + dz * dz);
}

inline float clear(glm::vec2 p, const Set &set, float radius) {
    return smooth(radius, radius + 1.5f, glm::distance(p, set.origin));
}

inline float clearPoint(glm::vec2 p, glm::vec2 center, float radius) {
    return smooth(radius, radius + 1.4f, glm::distance(p, center));
}

inline float rock(glm::vec2 p) {
    const float high = smooth(55.f, 115.f, massif(p) + hills(p));
    if (high == 0.f)
        return 0.f;
    return high * smooth(.48f, .86f, slope(p.x, p.y) + .16f * fbm(p / 28.f, 2));
}

inline float forestFloor(glm::vec2 p) { return zone(p, forest.origin, 160.f, 250.f); }

inline float woods(glm::vec2 p) {
    float w = smooth(-.2f, .18f, fbm(p / 150.f, 4));
    w = std::max(w, smooth(18.f, 68.f, massif(p) + hills(p)) * smooth(-.75f, -.25f, fbm(p / 55.f + 9.f, 3)));
    const glm::vec2 h = local(hillside, p);
    const float crest = smooth(.53f, .68f, hill(p) / 20.f + .08f * fbm(p / 22.f, 2));
    const float valley = smooth(-18.f, -33.f, h.y + 13.f * fbm(p / 37.f, 3));
    w = glm::mix(w, std::max(crest, valley * (h.x > 40.f ? 1.f : 0.f)),
                 zone(p, hillside.origin, 140.f, 230.f));
    const glm::vec2 m = local(meadow, p);
    const float line = smooth(41.f, 47.f, m.x + 16.f * fbm(p / 31.f, 3));
    w = glm::mix(w, line, zone(p, meadow.origin, 220.f, 320.f));
    const glm::vec2 field = local(pasture, p);
    const float treeLine = smooth(158.f, 175.f, field.x + 32.f * fbm(p / 64.f, 3));
    w = glm::mix(w, treeLine, zone(p, pasture.origin, 225.f, 310.f));
    const float banks = smooth(4.2f, 9.5f, stream(p) + 4.f * fbm(p / 19.f, 2)) *
                        smooth(-.35f, .1f, fbm(p / 41.f, 3));
    w = glm::mix(w, banks, zone(p, brook.origin, 150.f, 240.f) * streamReach(p));
    return w * (1.f - rock(p)) * (1.f - forestFloor(p)) * clear(p, brook, 3.2f);
}

inline float fringe(glm::vec2 p) {
    const float w = woods(p);
    const glm::vec2 m = local(meadow, p);
    const float x = m.x + 16.f * fbm(p / 31.f, 3);
    const float band = smooth(34.f, 44.f, x) * (1.f - smooth(56.f, 70.f, x)) * zone(p, meadow.origin, 220.f, 300.f);
    const float crest = hill(p) / 20.f;
    const float ridge = smooth(.08f, .28f, crest) * (1.f - smooth(.65f, .80f, crest)) *
                        zone(p, hillside.origin, 140.f, 230.f);
    return std::max({4.f * w * (1.f - w), band, ridge}) * (1.f - rock(p)) * clear(p, hillside, 6.f) *
           clear(p, meadow, 9.f);
}

inline float canopy(glm::vec2 p) { return forestFloor(p) * clear(p, forest, 7.f); }

inline float meadowland(glm::vec2 p) {
    return (1.f - woods(p)) * (1.f - forestFloor(p)) * (1.f - rock(p)) *
           smooth(.06f, .3f, elevation(p.x, p.y));
}

inline float blossom(glm::vec2 p) {
    const float patch = smooth(-.32f, .28f, fbm(p / 8.f, 3));
    const float near = std::max(zone(p, hillside.origin, 70.f, 140.f), zone(p, meadow.origin, 70.f, 150.f));
    return meadowland(p) * (.1f + .9f * patch) * (.04f + .96f * near);
}

inline float reeds(glm::vec2 p) {
    const float w = stream(p);
    const float band = smooth(.5f, 1.05f, w) * (1.f - smooth(2.f, 4.5f, w + 1.6f * fbm(p / 5.f, 2)));
    return band * streamReach(p) * clearPoint(p, brook.origin + left(brook.forward) * 2.15f, .80f);
}

}
