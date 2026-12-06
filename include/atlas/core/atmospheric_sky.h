#pragma once

#include "atlas/scene.h"
#include "opal/opal.h"

inline void bindAtmosphericSky(opal::Pipeline &pipeline, const Scene *scene) {
    const bool enabled = scene != nullptr && scene->isUsingAtmosphereSkybox();
    pipeline.setUniform1i("atmosphericSky.enabled", enabled ? 1 : 0);
    if (enabled) {
        const auto &atmosphere = scene->atmosphere;
        const auto direction = atmosphere.getSunAngle();
        const auto color = atmosphere.sunColor;
        pipeline.setUniform4f("atmosphericSky.sunDirectionIntensity",
                              direction.x, direction.y, direction.z,
                              atmosphere.getLightIntensity());
        pipeline.setUniform4f("atmosphericSky.sunColorSize", color.r, color.g,
                              color.b, atmosphere.sunSize);
    }
}
