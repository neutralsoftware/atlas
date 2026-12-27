#pragma once

#if defined(__METAL_VERSION__)
constant float ATM_PI = 3.14159265359f;
constant float SUN_ANGULAR_RADIUS = 0.00465f;
constant float MOON_ANGULAR_RADIUS = 0.00452f;
#else
static const float ATM_PI = 3.14159265359f;
static const float SUN_ANGULAR_RADIUS = 0.00465f;
static const float MOON_ANGULAR_RADIUS = 0.00452f;
#endif

struct AtmosphericSkyParameters {
    float4 sunDirectionIntensity;
    float4 sunColorSize;
    float4 planetParameters;
    float4 densityParameters;
    float4 rayleighScattering;
    float4 mieScattering;
    float4 mieAbsorption;
    float4 ozoneAbsorption;
    float4 groundAlbedo;
    float4 moonDirectionSize;
    float4 moonColorStars;
    uint viewSamples;
    uint enabled;
};

#if defined(__METAL_VERSION__)
AtmosphericSkyParameters copyAtmosphericSky(constant AtmosphericSkyParameters &sky) {
    return {sky.sunDirectionIntensity, sky.sunColorSize, sky.planetParameters,
            sky.densityParameters, sky.rayleighScattering, sky.mieScattering,
            sky.mieAbsorption, sky.ozoneAbsorption, sky.groundAlbedo,
            sky.moonDirectionSize, sky.moonColorStars, sky.viewSamples, sky.enabled};
}
#endif

float2 atmosphericRaySphere(float3 origin, float3 direction, float radius) {
    float b = dot(origin, direction);
    float originRadius = length(origin);
    float c = (originRadius - radius) * (originRadius + radius);
    float discriminant = b * b - c;
    if (discriminant < 0.0f) {
        return float2(-1.0f);
    }
    float root = sqrt(discriminant);
    return float2(-b - root, -b + root);
}

float3 atmosphericPlanetPosition(float3 worldPosition, AtmosphericSkyParameters sky) {
    float3 position = worldPosition * sky.planetParameters.w;
    float radius = sky.planetParameters.x;
    position.y += radius + sky.planetParameters.z;
    float altitude = length(position) - radius;
    if (altitude < 0.002f) {
        position = normalize(position) * (radius + 0.002f);
    }
    return position;
}

float atmosphericColumn(float altitude, float radius, float cosine,
                        float tangentAltitude, float tangentDistance,
                        float scaleHeight) {
    float height = max(scaleHeight, 0.001f);
    float curvature = (8.0f / ATM_PI) * height / radius;
    float upwardCosine = max(cosine, 0.0f);
    float column = 2.0f * height /
                   (upwardCosine + sqrt(upwardCosine * upwardCosine + curvature));
    if (cosine >= 0.0f) {
        return exp(-altitude / height) * column;
    }
    return exp(-tangentAltitude / height) * column *
           (2.0f - exp(-tangentDistance / column));
}

float3 atmosphericTransmittance(float3 position, float3 direction,
                                AtmosphericSkyParameters sky) {
    float radius = length(position);
    float planetRadius = sky.planetParameters.x;
    float altitude = max(radius - planetRadius, 0.0f);
    float cosine = clamp(dot(position, direction) / radius, -1.0f, 1.0f);
    float tangentDistance = max(-cosine * radius, 0.0f);
    float tangentRadius = sqrt(max(radius * radius - tangentDistance * tangentDistance, 0.0f));
    if (tangentRadius < planetRadius) {
        return float3(0.0f);
    }
    float tangentAltitude = tangentRadius - planetRadius;
    float rayleighDepth = atmosphericColumn(altitude, radius, cosine, tangentAltitude,
                                            tangentDistance, sky.densityParameters.x);
    float mieDepth = atmosphericColumn(altitude, radius, cosine, tangentAltitude,
                                       tangentDistance, sky.densityParameters.y);
    float ozoneCosine = sqrt(cosine * cosine + 2.0f * (abs(altitude - 25.0f) + 10.0f) / radius);
    float ozoneCoverage = 1.0f - smoothstep(25.0f, 42.0f, tangentAltitude);
    float ozoneDepth = 15.0f * sky.densityParameters.w * ozoneCoverage /
                       max(ozoneCosine, 0.05f);
    return exp(-(rayleighDepth * sky.rayleighScattering.xyz +
                 mieDepth * (sky.mieScattering.xyz + sky.mieAbsorption.xyz) +
                 ozoneDepth * sky.ozoneAbsorption.xyz));
}

float3 atmosphericNightRadiance(float elevation, AtmosphericSkyParameters sky) {
    float night = 1.0f - smoothstep(-0.25f, -0.035f, sky.sunDirectionIntensity.y);
    float moonUp = smoothstep(-0.04f, 0.30f, sky.moonDirectionSize.y);
    float horizon = exp(-7.0f * max(elevation, 0.0f));
    return night * (float3(0.0007f, 0.0011f, 0.0028f) +
                    horizon * float3(0.0018f, 0.0026f, 0.0042f) +
                    moonUp * sky.moonColorStars.xyz * (0.0015f + 0.007f * horizon));
}

float3 atmosphericDayFill(float elevation, AtmosphericSkyParameters sky) {
    float sunElevation = sky.sunDirectionIntensity.y;
    float day = smoothstep(-0.06f, 0.65f, sunElevation);
    float twilight = smoothstep(-0.21f, -0.04f, sunElevation) *
                     (1.0f - smoothstep(-0.01f, 0.25f, sunElevation));
    float horizon = exp(-5.0f * max(elevation, 0.0f));
    float3 blue = (1.0f - exp(-6.0f * sky.rayleighScattering.xyz)) *
                  (0.32f + 0.17f * horizon);
    float3 dusk = float3(0.018f, 0.031f, 0.065f) +
                  horizon * float3(0.13f, 0.055f, 0.012f);
    return (blue * day + dusk * twilight * 0.35f) *
           sky.sunColorSize.xyz * sky.sunDirectionIntensity.w;
}

float3 evaluateAtmosphericSkyIrradiance(float3 worldPosition, float3 normal,
                                       AtmosphericSkyParameters sky) {
    float3 position = atmosphericPlanetPosition(worldPosition, sky);
    float3 up = normalize(position);
    float altitude = max(length(position) - sky.planetParameters.x, 0.0f);
    float skyWeight = clamp(0.5f + 0.5f * dot(normal, up), 0.0f, 1.0f);
    float sunElevation = dot(sky.sunDirectionIntensity.xyz, up);
    float daylight = smoothstep(-0.09f, 0.55f, sunElevation);
    float density = exp(-altitude / max(4.0f * sky.densityParameters.x, 0.001f));
    float3 daylightColor = (1.0f - exp(-12.0f * sky.rayleighScattering.xyz)) *
                           sky.sunColorSize.xyz * sky.sunDirectionIntensity.w;
    float3 upper = density * (daylightColor * (0.46f * daylight) +
                              atmosphericDayFill(0.25f, sky) +
                              atmosphericNightRadiance(0.45f, sky));
    float3 ground = upper * sky.groundAlbedo.xyz * 0.42f;
    return ATM_PI * (upper * skyWeight + ground * (1.0f - skyWeight));
}

float atmosphericHash(float3 cell) {
    float3 p = cell * 0.1031f;
    p -= floor(p);
    p += float3(dot(p, p.yzx + 33.33f));
    float value = (p.x + p.y) * p.z;
    return value - floor(value);
}

float3 atmosphericStars(float3 direction, float elevation,
                        AtmosphericSkyParameters sky) {
    float visibility = (1.0f - smoothstep(-0.29f, -0.12f, sky.sunDirectionIntensity.y)) *
                       smoothstep(0.015f, 0.24f, elevation);
    if (visibility <= 0.0f || sky.moonColorStars.w <= 0.0f) {
        return float3(0.0f);
    }
    float2 sun = sky.sunDirectionIntensity.xy;
    float3 starSpace = float3(dot(direction.xy, sun),
                              dot(direction.xy, float2(-sun.y, sun.x)),
                              direction.z) * 92.0f;
    float3 cell = floor(starSpace);
    float seed = atmosphericHash(cell);
    if (seed < 0.945f) {
        return float3(0.0f);
    }
    float3 center = 0.24f + 0.52f * float3(
        atmosphericHash(cell + 17.0f), atmosphericHash(cell + 47.0f),
        atmosphericHash(cell + 91.0f));
    float size = 0.07f + 0.15f * pow(atmosphericHash(cell + 32.0f), 3.0f);
    float star = 1.0f - smoothstep(size * 0.15f, size, length(starSpace - cell - center));
    float3 tint = float3(0.72f, 0.83f, 1.0f) +
                  atmosphericHash(cell + 4.0f) * float3(0.42f, 0.16f, -0.19f);
    return tint * star * visibility * sky.moonColorStars.w *
           (0.025f + 0.35f * pow(atmosphericHash(cell + 62.0f), 5.0f));
}

float3 atmosphericCelestialRadiance(float3 direction, float elevation,
                                   AtmosphericSkyParameters sky) {
    float sunRadius = clamp(SUN_ANGULAR_RADIUS * sky.sunColorSize.w, 0.0001f, 0.2f);
    float solarDisc = smoothstep(cos(sunRadius), cos(0.84f * sunRadius),
                                 dot(direction, sky.sunDirectionIntensity.xyz));
    float3 radiance = solarDisc * sky.sunColorSize.xyz * sky.sunDirectionIntensity.w /
                      (ATM_PI * sin(sunRadius) * sin(sunRadius));

    float3 moon = sky.moonDirectionSize.xyz;
    float moonRadius = clamp(MOON_ANGULAR_RADIUS * sky.moonDirectionSize.w, 0.0001f, 0.2f);
    float moonCosine = dot(direction, moon);
    if (moonCosine >= cos(moonRadius)) {
        float3 local = (direction - moon * moonCosine) / sin(moonRadius);
        float3 surfaceNormal = local - moon * sqrt(max(1.0f - dot(local, local), 0.0f));
        float illumination = max(dot(surfaceNormal, sky.sunDirectionIntensity.xyz), 0.0f);
        float maria = sin(dot(surfaceNormal, float3(4.7f, 8.3f, 5.6f))) *
                      sin(dot(surfaceNormal, float3(-12.1f, 5.2f, 3.4f)));
        float surface = 0.53f + 0.19f * smoothstep(-0.3f, 0.6f, maria);
        float edge = smoothstep(cos(moonRadius), cos(0.85f * moonRadius), moonCosine);
        radiance += sky.moonColorStars.xyz * 5.0f * surface *
                    (0.02f + 0.98f * illumination) * edge;
    }
    return radiance + atmosphericStars(direction, elevation, sky);
}

float3 atmosphericRadiance(float3 worldPosition, float3 direction,
                           AtmosphericSkyParameters sky, uint samples, bool celestial) {
    if (sky.enabled == 0u) {
        return float3(0.0f);
    }
    float3 origin = atmosphericPlanetPosition(worldPosition, sky);
    float3 up = normalize(origin);
    float elevation = dot(direction, up);
    float planetRadius = sky.planetParameters.x;
    float2 atmosphereHit = atmosphericRaySphere(origin, direction, planetRadius + sky.planetParameters.y);
    float2 groundHit = atmosphericRaySphere(origin, direction, planetRadius);
    bool hitsGround = groundHit.x > 0.0f;
    float start = max(atmosphereHit.x, 0.0f);
    float end = hitsGround ? min(groundHit.x, atmosphereHit.y) : atmosphereHit.y;
    if (end <= start) {
        return celestial ? atmosphericCelestialRadiance(direction, elevation, sky) : float3(0.0f);
    }

    float3 sunDirection = sky.sunDirectionIntensity.xyz;
    float3 solarIrradiance = sky.sunColorSize.xyz * sky.sunDirectionIntensity.w;
    float3 radiance = float3(0.0f);
    float3 viewOpticalDepth = float3(0.0f);
    if (dot(up, sunDirection) > -0.25f) {
        float cosTheta = dot(direction, sunDirection);
        float rayleighPhase = (3.0f / (16.0f * ATM_PI)) * (1.0f + cosTheta * cosTheta);
        float g = clamp(sky.densityParameters.z, -0.95f, 0.95f);
        float mieDenominator = max(1.0f + g * g - 2.0f * g * cosTheta, 0.0001f);
        float miePhase = (1.0f - g * g) /
                         (4.0f * ATM_PI * mieDenominator * sqrt(mieDenominator));
        float endAltitude = length(origin + direction * end) - planetRadius;
        bool descending = endAltitude < length(origin) - planetRadius;
        float previousT = start;
        for (uint i = 0u; i < samples; ++i) {
            float u = float(i + 1u) / float(samples);
            float nearEnd = 1.0f - u;
            float fraction = descending ? 1.0f - nearEnd * nearEnd : u * u;
            float t = start + (end - start) * fraction;
            float stepLength = t - previousT;
            float3 position = origin + direction * (0.5f * (previousT + t));
            previousT = t;
            float altitude = max(length(position) - planetRadius, 0.0f);
            float rayleigh = exp(-altitude / max(sky.densityParameters.x, 0.001f));
            float mie = exp(-altitude / max(sky.densityParameters.y, 0.001f));
            float ozone = max(0.0f, 1.0f - abs(altitude - 25.0f) / 15.0f) * sky.densityParameters.w;
            float3 rayleighScatter = rayleigh * sky.rayleighScattering.xyz;
            float3 mieScatter = mie * sky.mieScattering.xyz;
            float3 opticalDepth = stepLength * (rayleighScatter + mieScatter +
                                  mie * sky.mieAbsorption.xyz + ozone * sky.ozoneAbsorption.xyz);
            float3 viewT = exp(-(viewOpticalDepth + 0.5f * opticalDepth));
            viewOpticalDepth += opticalDepth;
            float3 sunT = atmosphericTransmittance(position, sunDirection, sky);
            radiance += viewT * sunT * stepLength *
                        (rayleighScatter * rayleighPhase + mieScatter * miePhase);
        }
        radiance *= solarIrradiance;
    }

    float3 viewT = exp(-viewOpticalDepth);
    if (hitsGround) {
        float3 ground = origin + direction * end;
        float3 normal = normalize(ground);
        float sunlight = max(dot(normal, sunDirection), 0.0f);
        float3 groundLight = (atmosphericDayFill(0.4f, sky) +
                              atmosphericNightRadiance(0.4f, sky)) * ATM_PI;
        if (sunlight > 0.0f) {
            groundLight += solarIrradiance * sunlight *
                           atmosphericTransmittance(ground + normal * 0.002f, sunDirection, sky);
        }
        return radiance + viewT * sky.groundAlbedo.xyz * groundLight / ATM_PI;
    }

    radiance += atmosphericDayFill(elevation, sky) + atmosphericNightRadiance(elevation, sky);
    if (celestial) {
        float3 celestialRadiance = atmosphericCelestialRadiance(direction, elevation, sky);
        if (any(celestialRadiance > 0.0f)) {
            radiance += celestialRadiance * atmosphericTransmittance(origin, direction, sky);
        }
    }
    return radiance;
}

uint atmosphericViewSampleCount(float3 direction, AtmosphericSkyParameters sky) {
    float horizon = 1.0f - smoothstep(0.05f, 0.6f, abs(direction.y));
    uint highSamples = clamp(sky.viewSamples, 4u, 24u);
    return max(4u, uint(float(highSamples) * (0.5f + 0.5f * horizon) + 0.5f));
}

float3 evaluateAtmosphericSkyRadiance(float3 worldPosition, float3 direction,
                                     AtmosphericSkyParameters sky) {
    direction = normalize(direction);
    return atmosphericRadiance(worldPosition, direction, sky,
                               atmosphericViewSampleCount(direction, sky), true);
}

float3 evaluateAtmosphericSkyLighting(float3 worldPosition, float3 direction,
                                     AtmosphericSkyParameters sky) {
    return atmosphericRadiance(worldPosition, normalize(direction), sky, 4u, false);
}

float3 evaluateAtmosphericSkyReflection(float3 worldPosition, float3 direction,
                                       float3 normal, float roughness,
                                       AtmosphericSkyParameters sky) {
    float spread = roughness * roughness;
    float averageWeight = smoothstep(0.0f, 0.85f, roughness);
    float3 average = evaluateAtmosphericSkyIrradiance(worldPosition, normal, sky) / ATM_PI;
    if (averageWeight >= 1.0f) {
        return average;
    }
    float3 reflection = normalize(direction * (1.0f - 0.55f * spread) +
                                  normal * (0.55f * spread));
    if (roughness >= 0.30f) {
        float elev = max(reflection.y, 0.0f);
        float horizon = exp(-4.5f * elev);
        float sunCos = max(dot(reflection, sky.sunDirectionIntensity.xyz), 0.0f);
        float sunElev = max(sky.sunDirectionIntensity.y, 0.0f);
        float3 skyZenith = (1.0f - exp(-10.0f * sky.rayleighScattering.xyz)) *
                           sky.sunColorSize.xyz * sky.sunDirectionIntensity.w * (0.42f * smoothstep(-0.08f, 0.55f, sky.sunDirectionIntensity.y));
        float3 skyGrad = skyZenith * (1.0f - 0.35f * horizon) + atmosphericDayFill(elev, sky) + atmosphericNightRadiance(elev, sky);
        float3 sunGlow = sky.sunColorSize.xyz * sky.sunDirectionIntensity.w * pow(sunCos, 8.0f) * (0.14f * smoothstep(0.0f, 0.25f, sunElev));
        float3 fastSky = reflection.y >= 0.0f ? (skyGrad + sunGlow) : average * sky.groundAlbedo.xyz * 0.55f;
        return fastSky * (1.0f - averageWeight) + average * averageWeight;
    }
    float3 radiance = evaluateAtmosphericSkyLighting(worldPosition, reflection, sky);
    return radiance * (1.0f - averageWeight) + average * averageWeight;
}
