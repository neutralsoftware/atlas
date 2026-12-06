#pragma once

static const float ATM_PI = 3.14159265359f;

struct AtmosphericSkyParameters
{
    float4 sunDirectionIntensity;
    float4 sunColorSize;

    float4 planetParameters;
    float4 densityParameters;

    float4 rayleighScattering;
    float4 mieScattering;
    float4 mieAbsorption;
    float4 ozoneAbsorption;

    float4 groundAlbedo;

    uint viewSamples;
    uint enabled;
};

struct AtmosphericDensity
{
    float rayleigh;
    float mie;
    float ozone;
}

AtmosphericDensity evaluateAtmosphericDensity(float altitude, AtmosphericSkyParameters sky)
{
    altitude = max(altitude, 0.0f);

    AtmosphericDensity density;
    density.rayleigh = exp(-altitude / sky.densityParameters.x);

    density.mie = exp(-altitude / sky.densityParameters.y);

    density.ozone = max(0.0f, 1.0f - abs(altitude - 25.0f) / 15.0f) * sky.densityParameters.w;

    return density;
}

float atmosphericRayleighPhase(float cosTheta)
{
    return(3.0f /(16.0f * ATM_PI)) *(1.0f + cosTheta * cosTheta);
}

float atmosphericMiePhase(float cosTheta, float g)
{
    float g2 = g * g;

    float denominator = max(1.0f + g2 - 2.0f * g * cosTheta,
        1e-6f);

    return(1.0f - g2) /(4.0f * ATM_PI * pow(denominator, 1.5f));
}

float2 atmosphericRaySphere(float3 origin,
    float3 direction,
    float radius)
{
    float b = dot(origin, direction);
    float c = dot(origin, origin) - radius * radius;

    float discriminant = b * b - c;

    if (discriminant < 0.0f)
        return float2(-1.0f, -1.0f);

    float root = sqrt(discriminant);

    return float2(-b - root, -b + root);
}

float3 atmosphericPlanetPosition(float3 worldPosition,
    AtmosphericSkyParameters sky)
{
    float3 position =
    worldPosition * sky.planetParameters.w;

    position.y += sky.planetParameters.x
    + sky.planetParameters.z;

    return position;
}

float atmosphericAltitude(float3 planetPosition,
    AtmosphericSkyParameters sky)
{
    return length(planetPosition)
    - sky.planetParameters.x;
}

float3 atmosphericExtinction(AtmosphericDensity density,
    AtmosphericSkyParameters sky)
{
    return
    density.rayleigh * sky.rayleighScattering.xyz
    +
    density.mie *(sky.mieScattering.xyz +
        sky.mieAbsorption.xyz)
    +
    density.ozone * sky.ozoneAbsorption.xyz;
}

float3 atmosphericOpticalDepth(float3 origin,
    float3 direction,
    float distance,
    AtmosphericSkyParameters sky)
{
    const uint SAMPLE_COUNT = 32;

    float stepSize = distance / float(SAMPLE_COUNT);
    float3 opticalDepth = float3(0.0f);

    for (uint i = 0; i < SAMPLE_COUNT; ++i)
    {
        float t =(float(i) + 0.5f) * stepSize;

        float3 position = origin + direction * t;
        float altitude = atmosphericAltitude(position, sky);

        AtmosphericDensity density =
        evaluateAtmosphericDensity(altitude, sky);

        opticalDepth += atmosphericExtinction(density, sky) * stepSize;
    }

    return opticalDepth;
}

float3 atmosphericTransmittance(float3 origin,
    float3 direction,
    float distance,
    AtmosphericSkyParameters sky)
{
    return exp(-atmosphericOpticalDepth(origin, direction, distance, sky));
}

bool atmosphericHitsGround(float3 origin,
    float3 direction,
    float radius)
{
    float2 hit = atmosphericRaySphere(origin, direction, radius);

    return hit.x > 0.0f ||(hit.y > 0.0f && length(origin) <= radius);
}

float3 atmosphericSolarDisc(float3 direction,
    AtmosphericSkyParameters sky)
{
    float3 sunDirection = normalize(sky.sunDirectionIntensity.xyz);

    float angularRadius = max(sky.sunColorSize.w, 1e-5f);

    if (dot(direction, sunDirection) <
        cos(angularRadius))
    {
        return float3(0.0f);
    }

    float s = sin(angularRadius);
    float projectedSolidAngle = ATM_PI * s * s;

    return sky.sunColorSize.xyz *
        sky.sunDirectionIntensity.w /
    projectedSolidAngle;
}

float3 evaluateAtmosphericSkyRadiance(float3 worldPosition,
    float3 direction,
    AtmosphericSkyParameters sky)
{
    if (sky.enabled == 0)
        return float3(0.0f);

    direction = normalize(direction);

    float3 sunDirection = normalize(sky.sunDirectionIntensity.xyz);

    float3 solarIrradiance =
    sky.sunColorSize.xyz *
        sky.sunDirectionIntensity.w;

    float planetRadius = sky.planetParameters.x;

    float atmosphereRadius =
    planetRadius + sky.planetParameters.y;

    float3 origin = atmosphericPlanetPosition(worldPosition, sky);

    float originRadius = length(origin);

    if (originRadius < planetRadius + 0.001f)
    {
        origin = normalize(origin) *(planetRadius + 0.001f);
    }

    float2 atmosphereHit = atmosphericRaySphere(origin, direction, atmosphereRadius);

    if (atmosphereHit.y <= 0.0f)
        return float3(0.0f);

    float tStart = max(atmosphereHit.x, 0.0f);
    float tEnd = atmosphereHit.y;

    float2 groundHit = atmosphericRaySphere(origin, direction, planetRadius);

    bool hitsGround = groundHit.x > 0.0f;

    if (hitsGround)
        tEnd = min(tEnd, groundHit.x);

    if (tEnd <= tStart)
        return float3(0.0f);

    float cosTheta = dot(direction, sunDirection);

    float phaseR = atmosphericRayleighPhase(cosTheta);

    float phaseM = atmosphericMiePhase(cosTheta, sky.densityParameters.z);

    float stepSize =(tEnd - tStart) / float(sky.viewSamples);

    float3 radiance = float3(0.0f);
    float3 viewOpticalDepth = float3(0.0f);

    for (uint i = 0; i < sky.viewSamples; ++i)
    {
        float t = tStart +(float(i) + 0.5f) * stepSize;

        float3 position = origin + direction * t;

        float altitude = atmosphericAltitude(position, sky);

        AtmosphericDensity density =
        evaluateAtmosphericDensity(altitude, sky);

        float3 extinction = atmosphericExtinction(density, sky);

        float3 viewT = exp(-(viewOpticalDepth +
                extinction * stepSize * 0.5f));

        viewOpticalDepth += extinction * stepSize;

        if (atmosphericHitsGround(position, sunDirection, planetRadius))
        {
            continue;
        }

        float2 sunHit = atmosphericRaySphere(position,
            sunDirection,
            atmosphereRadius);

        float3 sunT = atmosphericTransmittance(position,
            sunDirection,
            max(sunHit.y, 0.0f),
            sky);

        float3 scattering =
        density.rayleigh *
            sky.rayleighScattering.xyz * phaseR
        +
        density.mie *
            sky.mieScattering.xyz * phaseM;

        radiance +=
        solarIrradiance *
            scattering *
            viewT *
            sunT *
            stepSize;
    }

    if (!hitsGround)
    {
        radiance += atmosphericSolarDisc(direction, sky) * exp(-viewOpticalDepth);
    }

    return radiance;
}


float3 evaluateAtmosphericSkyIrradiance(float3 worldPosition,
    float3 normal,
    AtmosphericSkyParameters sky)
{
    normal = normalize(normal);

    float3 up = abs(normal.y) < 0.999f
    ? float3(0.0f, 1.0f, 0.0f)
    : float3(1.0f, 0.0f, 0.0f);

    float3 tangent = normalize(cross(up, normal));
    float3 bitangent = cross(normal, tangent);

    float3 irradiance = float3(0.0f);

    for (uint i = 0; i < sky.viewSamples; ++i)
    {
        float u =(float(i) + 0.5f) / float(sky.viewSamples);

        float v = frac(float(i) * 0.61803398875f);

        float r = sqrt(u);
        float phi = 2.0f * ATM_PI * v;

        float3 localDirection = float3(r * cos(phi),
            r * sin(phi),
            sqrt(1.0f - u));

        float3 sampleDirection =
        tangent * localDirection.x +
        bitangent * localDirection.y +
        normal * localDirection.z;

        irradiance += evaluateAtmosphericSkyRadiance(worldPosition,
            sampleDirection,
            sky);
    }

    return irradiance * ATM_PI / float(sky.viewSamples);
}
