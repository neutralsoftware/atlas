#pragma once

#include "atlas/scene.h"
#include "opal/opal.h"

inline void bindAtmosphericSky(opal::Pipeline &pipeline, const Scene *scene) {
    const bool enabled = scene != nullptr && scene->isUsingAtmosphereSkybox();
    pipeline.setUniform1i("atmosphericSky.enabled", enabled ? 1 : 0);
    if (enabled) {
        const auto &atmosphere = scene->atmosphere;
        const auto sky = atmosphere.sky;
        const auto direction = atmosphere.getSunAngle();
        const auto color = atmosphere.sunColor;
        pipeline.setUniform1i("atmosphericSky.viewSamples", sky.viewSamples);
        pipeline.setUniform4f("atmosphericSky.sunDirectionIntensity",
                              direction.x, direction.y, direction.z,
                              atmosphere.getLightIntensity());
        pipeline.setUniform4f("atmosphericSky.sunColorSize", color.r, color.g,
                              color.b, atmosphere.sunSize);

        pipeline.setUniform4f("atmosphericSky.planetParameters",
                              sky.planetRadius, sky.atmosphereHeight,
                              sky.observerAltitudeOffset,
                              sky.worldUnitsToKilometers);
        pipeline.setUniform4f("atmosphericSky.densityParameters",
                              sky.rayleighScaleHeight, sky.mieScaleHeight,
                              sky.mieAnisotropy, sky.ozoneMultiplier);

        pipeline.setUniform4f(
            "atmosphericSky.rayleighScattering", sky.rayleighScattering.x,
            sky.rayleighScattering.y, sky.rayleighScattering.z, 0.0f);
        pipeline.setUniform4f("atmosphericSky.mieScattering",
                              sky.mieScattering.x, sky.mieScattering.y,
                              sky.mieScattering.z, 0.0f);

        pipeline.setUniform4f("atmosphericSky.mieAbsorption",
                              sky.mieAbsorption.x, sky.mieAbsorption.y,
                              sky.mieAbsorption.z, 0.0f);

        pipeline.setUniform4f("atmosphericSky.ozoneAbsorption",
                              sky.ozoneAbsorption.x, sky.ozoneAbsorption.y,
                              sky.ozoneAbsorption.z, 0.0f);

        pipeline.setUniform4f("atmosphericSky.groundAlbedo", sky.groundAlbedo.r,
                              sky.groundAlbedo.g, sky.groundAlbedo.b, 0.0f);
    }
}
