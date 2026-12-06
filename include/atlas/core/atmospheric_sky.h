#pragma once

#include "atlas/scene.h"
#include "opal/opal.h"
#include <algorithm>
#include <cstddef>
#include <functional>
#include <initializer_list>

inline std::size_t bindAtmosphericSky(opal::Pipeline &pipeline, const Scene *scene) {
    const bool enabled = scene != nullptr && scene->isUsingAtmosphereSkybox();
    pipeline.setUniform1i("atmosphericSky.enabled", enabled ? 1 : 0);
    if (!enabled) {
        return 0;
    }

    const auto &atmosphere = scene->atmosphere;
    const auto &sky = atmosphere.sky;
    const auto sun = atmosphere.getSunAngle();
    const auto moon = atmosphere.getMoonAngle();
    const auto sunColor = atmosphere.sunColor;
    const auto moonColor = atmosphere.moonColor;
    const auto samples = std::clamp(sky.viewSamples, 4u, 24u);
    std::size_t signature = samples;
    auto bindVector = [&](const char *name, float x, float y, float z, float w) {
        pipeline.setUniform4f(name, x, y, z, w);
        for (float value : {x, y, z, w}) {
            signature ^= std::hash<float>{}(value) + 0x9e3779b9u +
                         (signature << 6) + (signature >> 2);
        }
    };

    pipeline.setUniform1i("atmosphericSky.viewSamples", static_cast<int>(samples));
    bindVector("atmosphericSky.sunDirectionIntensity", sun.x, sun.y, sun.z,
               std::max(sky.solarIrradiance, 0.0f));
    bindVector("atmosphericSky.sunColorSize", sunColor.r, sunColor.g, sunColor.b,
               atmosphere.sunSize);
    bindVector("atmosphericSky.planetParameters", sky.planetRadius,
               sky.atmosphereHeight, sky.observerAltitudeOffset, sky.worldUnitsToKilometers);
    bindVector("atmosphericSky.densityParameters", sky.rayleighScaleHeight,
               sky.mieScaleHeight, sky.mieAnisotropy, sky.ozoneMultiplier);
    bindVector("atmosphericSky.rayleighScattering", sky.rayleighScattering.x,
               sky.rayleighScattering.y, sky.rayleighScattering.z, 0.0f);
    bindVector("atmosphericSky.mieScattering", sky.mieScattering.x,
               sky.mieScattering.y, sky.mieScattering.z, 0.0f);
    bindVector("atmosphericSky.mieAbsorption", sky.mieAbsorption.x,
               sky.mieAbsorption.y, sky.mieAbsorption.z, 0.0f);
    bindVector("atmosphericSky.ozoneAbsorption", sky.ozoneAbsorption.x,
               sky.ozoneAbsorption.y, sky.ozoneAbsorption.z, 0.0f);
    bindVector("atmosphericSky.groundAlbedo", sky.groundAlbedo.r,
               sky.groundAlbedo.g, sky.groundAlbedo.b, 0.0f);
    bindVector("atmosphericSky.moonDirectionSize", moon.x, moon.y, moon.z,
               atmosphere.moonSize);
    bindVector("atmosphericSky.moonColorStars", moonColor.r, moonColor.g, moonColor.b,
               atmosphere.starIntensity);
    return signature;
}
