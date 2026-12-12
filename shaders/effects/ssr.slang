#if defined(ATLAS_FRAGMENT)
#include "utils/atmosphericSky.slang"
#include "utils/global_clouds.slang"
#include "utils/environment_reflection.slang"

[[vk::binding(2, 1)]] ConstantBuffer<AtmosphericSkyParameters> atmosphericSky;
[[vk::binding(3, 1)]] ConstantBuffer<GlobalCloudParameters> globalClouds;

struct Uniforms
{
    row_major float4x4 projection;
    row_major float4x4 view;
    float3 cameraPosition;
    float nearPlane;
    int orthographic;
    float3 ambientSpecular;
};

struct SSRParameters
{
    float maxDistance;
    int steps;
    int binarySteps;
    float maxRoughness;
    int debugMode;
    int reflectionsEnabled;
    int transmissionEnabled;
    int dispersionEnabled;
    int volumesEnabled;
    int environmentEnabled;
    int ssaoEnabled;
};

struct FragmentOutput
{
    float4 FragColor : SV_Target0;
};

struct FragmentInput
{
    [[vk::location(0)]] float2 TexCoord : TEXCOORD0;
};

float3 fresnelSchlick(float  cosTheta, float3  F0)
{
    return F0 + ((float3(1.0) - F0) * powr(1.0 - cosTheta, 5.0));
}

float3 sampleScreenTransmission(float2 uv, float3 normal, float3 viewDir,
                                float roughness, float ior, float abbeNumber,
                                float attenuationDistance,
                                float3 attenuationColor,
                                float mediumExtinction,
                                SSRParameters parameters,
                                Uniforms uniforms, Sampler2D sceneColor)
{
    float3 viewNormal =
        normalize((mul(float4(normal, 0.0), uniforms.view)).xyz);
    float3 incident =
        normalize((mul(float4(-viewDir, 0.0), uniforms.view)).xyz);
    float3 refracted = refract(incident, viewNormal, 1.0 / max(ior, 1.0001));
    if (dot(refracted, refracted) < 0.000001)
    {
        refracted = reflect(incident, viewNormal);
    }
    float2 screenDirection = refracted.xy /
                             max(abs(refracted.z), 0.35);
    float distortion = lerp(0.012, 0.045,
                            clamp((ior - 1.0) / 1.5, 0.0, 1.0));
    distortion *= lerp(1.0, 0.55, roughness);
    float2 refractedUV = clamp(uv + clamp(screenDirection, float2(-1.0),
                                          float2(1.0)) * distortion,
                                float2(0.002), float2(0.998));
    float spread = parameters.dispersionEnabled != 0 && abbeNumber > 0.0
                       ? clamp((ior - 1.0) / max(abbeNumber, 1.0) * 0.035,
                               0.0, 0.006)
                       : 0.0;
    float2 dispersionAxis = dot(screenDirection, screenDirection) > 0.000001
                                ? normalize(screenDirection)
                                : normalize(viewNormal.xy + float2(0.0001));
    float3 transmitted;
    if (spread > 0.0)
    {
        transmitted = float3(
            sceneColor.Sample(clamp(refractedUV + dispersionAxis * spread,
                                    float2(0.002), float2(0.998))).x,
            sceneColor.Sample(refractedUV).y,
            sceneColor.Sample(clamp(refractedUV - dispersionAxis * spread,
                                    float2(0.002), float2(0.998))).z);
    }
    else
    {
        transmitted = sceneColor.Sample(refractedUV).xyz;
    }
    float pathLength = lerp(0.08, 0.35,
                            1.0 - abs(dot(normalize(normal),
                                          normalize(viewDir))));
    float3 absorption = powr(
        clamp(attenuationColor, float3(0.0001), float3(1.0)),
        float3(pathLength / max(attenuationDistance, 0.0001)));
    float volumeTransmission = parameters.volumesEnabled != 0
                                   ? exp(-max(mediumExtinction, 0.0) * pathLength)
                                   : 1.0;
    return transmitted * absorption * volumeTransmission;
}

[[vk::binding(0, 1)]] ConstantBuffer<Uniforms> uniforms;
[[vk::binding(1, 1)]] ConstantBuffer<SSRParameters> sSRParameters;
[[vk::binding(0, 2)]] Sampler2D gPosition;
[[vk::binding(1, 2)]] Sampler2D gNormal;
[[vk::binding(2, 2)]] Sampler2D gAlbedoSpec;
[[vk::binding(3, 2)]] Sampler2D gMaterial;
[[vk::binding(4, 2)]] Sampler2D sceneColor;
[[vk::binding(5, 2)]] Sampler2D ssao;
[[vk::binding(7, 2)]] Sampler2D gOptical;
[[vk::binding(8, 2)]] Sampler2D gMedium;
[[vk::binding(0, 3)]] SamplerCube skybox;

struct ReflectionRay
{
    float2 uvStart;
    float2 uvDelta;
    float3 viewStart;
    float3 viewEnd;
    float3 viewDirection;
    float3 worldStart;
    float3 worldDirection;
    float invWStart;
    float invWEnd;
};

float2 projectScreen(float4 clip)
{
    return clip.xy / clip.w * float2(0.5, -0.5) + 0.5;
}

float3 viewAt(ReflectionRay ray, float t)
{
    return lerp(ray.viewStart * ray.invWStart, ray.viewEnd * ray.invWEnd, t) /
           lerp(ray.invWStart, ray.invWEnd, t);
}

float3 reflectionViewDirection(float3 worldPosition)
{
    return uniforms.orthographic != 0
        ? normalize(float3(uniforms.view[0][2], uniforms.view[1][2], uniforms.view[2][2]))
        : normalize(uniforms.cameraPosition - worldPosition);
}

float depthGap(ReflectionRay ray, float t, float2 dimensions, float2 sourcePixel)
{
    float2 uv = ray.uvStart + ray.uvDelta * t;
    float2 pixel = floor(uv * dimensions);
    if (all(pixel == sourcePixel))
        return -1e20;
    float2 center = (pixel + 0.5) / dimensions;
    float4 surface = gPosition.SampleLevel(center, 0);
    if (surface.w >= 1.0 || !all(isfinite(surface)))
        return -1e20;

    float3 viewPosition = viewAt(ray, t);
    float surfaceZ = mul(float4(surface.xyz, 1.0), uniforms.view).z;
    float depthDelta = surfaceZ - viewPosition.z;
    if (abs(depthDelta) > max(0.06, abs(surfaceZ) * 0.035))
        return depthDelta;

    float3 normal = gNormal.SampleLevel(center, 0).xyz;
    float facing = dot(normal, reflectionViewDirection(surface.xyz));
    if (facing <= 0.05)
        return depthDelta;
    float distance = dot(viewPosition - ray.viewStart, ray.viewDirection);
    float3 worldPosition = ray.worldStart + ray.worldDirection * distance;
    return dot(surface.xyz - worldPosition, normal);
}

float3 reflectionHitColor(float2 hitUV, float2 dimensions, float2 center,
                           float3 surface, float3 surfaceNormal)
{
    float2 texel = hitUV * dimensions - 0.5;
    float2 base = floor(texel);
    float2 f = frac(texel);
    float3 color = float3(0.0);
    float totalWeight = 0.0;
    [unroll]
    for (int y = 0; y < 2; ++y)
    {
        [unroll]
        for (int x = 0; x < 2; ++x)
        {
            float2 tap = (clamp(base + float2(x, y), 0.0, dimensions - 1.0) + 0.5) / dimensions;
            float4 position = gPosition.SampleLevel(tap, 0);
            float3 offset = position.xyz - surface;
            float weight = (x == 0 ? 1.0 - f.x : f.x) * (y == 0 ? 1.0 - f.y : f.y);
            if (position.w < 1.0 && abs(dot(offset, surfaceNormal)) <= max(0.003, length(offset) * 0.18))
            {
                color += sceneColor.SampleLevel(tap, 0).xyz * weight;
                totalWeight += weight;
            }
        }
    }
    return totalWeight > 0.001 ? color / totalWeight : sceneColor.SampleLevel(center, 0).xyz;
}

float4 validateReflectionHit(ReflectionRay ray, float3 origin, float3 direction,
                             float2 dimensions, float2 sourcePixel, float candidateT,
                             float startT, float endT, float originBias, float maxDistance)
{
    float2 candidateUV = ray.uvStart + ray.uvDelta * candidateT;
    float2 pixel = floor(candidateUV * dimensions);
    if (all(pixel == sourcePixel))
        return float4(0.0);
    float2 center = (pixel + 0.5) / dimensions;
    float4 surface = gPosition.SampleLevel(center, 0);
    float3 normal = gNormal.SampleLevel(center, 0).xyz;
    float normalSq = dot(normal, normal);
    if (surface.w >= 1.0 || !all(isfinite(surface)) || !isfinite(normalSq) || normalSq <= 0.01)
        return float4(0.0);

    normal *= rsqrt(normalSq);
    float facing = dot(normal, -direction);
    float visibleFacing = dot(normal, reflectionViewDirection(surface.xyz));
    if (facing <= 0.02 || visibleFacing <= 0.02)
        return float4(0.0);
    float distance = dot(origin - surface.xyz, normal) / facing;
    if (distance <= originBias || distance > maxDistance)
        return float4(0.0);

    float4 hitView = mul(float4(origin + direction * distance, 1.0), uniforms.view);
    float2 hitUV = projectScreen(mul(hitView, uniforms.projection));
    if (any(hitUV <= 0.0) || any(hitUV >= 1.0))
        return float4(0.0);
    float2 pixelError = abs(hitUV * dimensions - (pixel + 0.5));
    float footprint = max(pixelError.x, pixelError.y);
    if (footprint > 1.25)
        return float4(0.0);
    float2 rayPixels = ray.uvDelta * dimensions;
    bool useX = abs(rayPixels.x) > abs(rayPixels.y);
    float axisSpan = useX ? rayPixels.x : rayPixels.y;
    if (abs(axisSpan) < 1e-5)
        return float4(0.0);
    float axisPosition = useX ? hitUV.x - ray.uvStart.x : hitUV.y - ray.uvStart.y;
    float hitT = axisPosition * (useX ? dimensions.x : dimensions.y) / axisSpan;
    float tolerance = 1.25 / abs(axisSpan);
    if (hitT < startT - tolerance || hitT > endT + tolerance)
        return float4(0.0);

    float2 edge = min(hitUV, 1.0 - hitUV);
    float confidence = smoothstep(0.02, 0.24, facing) *
                       smoothstep(0.10, 0.32, visibleFacing) *
                       smoothstep(0.0, 0.09, min(edge.x, edge.y)) *
                       (1.0 - smoothstep(sSRParameters.maxDistance * 0.72,
                                         sSRParameters.maxDistance, distance));
    return float4(reflectionHitColor(hitUV, dimensions, center, surface.xyz, normal), confidence);
}

float4 traceReflection(float2 sourceUV, float3 worldPosition, float3 normal,
                       float3 direction, float roughness)
{
    float3 origin = mul(float4(worldPosition, 1.0), uniforms.view).xyz;
    float3 rayDirection = normalize(mul(float4(direction, 0.0), uniforms.view).xyz);
    float originBias = max(0.012, -origin.z * 0.0014);
    float3 worldOrigin = worldPosition + (normal + direction) * originBias;
    origin = mul(float4(worldOrigin, 1.0), uniforms.view).xyz;
    float nearZ = -max(uniforms.nearPlane * 1.01, 0.001);
    if (origin.z >= nearZ)
        return float4(0.0);
    float maxDistance = sSRParameters.maxDistance;
    if (rayDirection.z > 0.0001)
        maxDistance = min(maxDistance, (nearZ - origin.z) / rayDirection.z);

    ReflectionRay ray;
    ray.viewStart = origin;
    ray.viewDirection = rayDirection;
    ray.worldStart = worldOrigin;
    ray.worldDirection = direction;
    ray.viewEnd = origin + rayDirection * maxDistance;
    float4 clipStart = mul(float4(ray.viewStart, 1.0), uniforms.projection);
    float4 clipEnd = mul(float4(ray.viewEnd, 1.0), uniforms.projection);
    ray.invWStart = rcp(clipStart.w);
    ray.invWEnd = rcp(clipEnd.w);
    ray.uvStart = projectScreen(clipStart);
    ray.uvDelta = projectScreen(clipEnd) - ray.uvStart;
    if (any(ray.uvStart <= 0.0) || any(ray.uvStart >= 1.0))
        return float4(0.0);
    float2 edgeDistance = float2(ray.uvDelta.x > 0.0 ? 1.0 - ray.uvStart.x : ray.uvStart.x,
                                 ray.uvDelta.y > 0.0 ? 1.0 - ray.uvStart.y : ray.uvStart.y);
    float2 toEdge = edgeDistance / max(abs(ray.uvDelta), 1e-6);
    float tMax = min(1.0, min(toEdge.x, toEdge.y) * 0.999);

    uint width, height;
    gPosition.GetDimensions(width, height);
    float2 dimensions = float2(width, height);
    float2 sourcePixel = floor(sourceUV * dimensions);
    float2 extent = abs(ray.uvDelta) * dimensions;
    float pixels = max(extent.x, extent.y) * tMax;
    if (pixels < 1.0)
        return float4(0.0);
    int steps = clamp(int(ceil(pixels * 0.5)), 1, sSRParameters.steps);
    float nearCoverage = min(2.0 * float(steps) / pixels, 1.0);
    float previousT = 0.0;
    float previousGap = -1e20;
    for (int step = 1; step <= steps; ++step)
    {
        float fraction = float(step) / float(steps);
        float t = tMax * lerp(fraction * fraction, fraction, nearCoverage);
        float2 uv = ray.uvStart + ray.uvDelta * t;
        if (all(floor(uv * dimensions) == sourcePixel))
            continue;

        float gap = depthGap(ray, t, dimensions, sourcePixel);
        if (previousGap <= 0.0 && gap > 0.0)
        {
            float lo = previousT;
            float hi = t;
            for (int iteration = 0; iteration < sSRParameters.binarySteps; ++iteration)
            {
                float midpoint = 0.5 * (lo + hi);
                if (depthGap(ray, midpoint, dimensions, sourcePixel) > 0.0)
                    hi = midpoint;
                else
                    lo = midpoint;
            }
            float4 hit = validateReflectionHit(ray, worldOrigin, direction, dimensions,
                                                sourcePixel, hi, previousT, t, originBias, maxDistance);
            float2 entryPixel = floor((ray.uvStart + ray.uvDelta * lo) * dimensions);
            float2 exitPixel = floor((ray.uvStart + ray.uvDelta * hi) * dimensions);
            if (hit.w <= 0.001 && any(entryPixel != exitPixel))
            {
                hit = validateReflectionHit(ray, worldOrigin, direction, dimensions,
                                            sourcePixel, lo, previousT, t, originBias, maxDistance);
            }
            if (hit.w > 0.001)
            {
                hit.w *= 1.0 - smoothstep(sSRParameters.maxRoughness * 0.45,
                                         sSRParameters.maxRoughness, roughness);
                return hit;
            }
        }
        previousT = t;
        previousGap = gap;
    }
    return float4(0.0);
}

float3 environmentReflection(float3 position, float3 direction, float3 normal, float roughness)
{
    if (sSRParameters.environmentEnabled == 0)
        return float3(0.0);
    float3 radiance = atmosphericSky.enabled != 0
        ? cloudFilteredSkyLight(evaluateAtmosphericSkyReflection(position, direction, normal, roughness, atmosphericSky),
                                position, direction, globalClouds)
        : max(skybox.SampleLevel(direction, 0).xyz, 0.0);
    if (atmosphericSky.enabled == 0 && dot(radiance, float3(0.2126, 0.7152, 0.0722)) <= 0.0001)
        radiance = uniforms.ambientSpecular;
    return radiance * lerp(1.0, 0.15, roughness);
}

[shader("fragment")]
FragmentOutput fragmentMain(FragmentInput input)
{
    FragmentOutput output = {};
    float2 uv = input.TexCoord;
    float4 position = gPosition.SampleLevel(uv, 0);
    float3 normal = gNormal.SampleLevel(uv, 0).xyz;
    float normalSq = dot(normal, normal);
    if (position.w >= 1.0 || !all(isfinite(position)) || !isfinite(normalSq) || normalSq <= 0.000001)
        return output;
    normal *= rsqrt(normalSq);
    float4 material = gMaterial.SampleLevel(uv, 0);
    float metallic = saturate(material.x);
    float roughness = saturate(material.y);
    float reflectivity = saturate(material.w);
    float4 optical = gOptical.SampleLevel(uv, 0);
    float ior = sSRParameters.transmissionEnabled != 0 && optical.y > 1.001 ? optical.y : 1.5;
    float transmission = sSRParameters.transmissionEnabled != 0 ? saturate(optical.x) : 0.0;
    float3 viewDirection = reflectionViewDirection(position.xyz);
    float dielectricF0 = powr((ior - 1.0) / (ior + 1.0), 2.0);
    float confidence = 0.0;
    float3 correction = float3(0.0);
    if (sSRParameters.reflectionsEnabled != 0 && roughness < sSRParameters.maxRoughness &&
        (metallic > 0.0 || reflectivity > 0.0 || transmission > 0.0))
    {
        float3 direction = reflect(-viewDirection, normal);
        float4 hit = traceReflection(uv, position.xyz, normal, direction, roughness);
        confidence = hit.w;
        if (confidence > 0.0)
        {
            float4 albedoAO = gAlbedoSpec.SampleLevel(uv, 0);
            float3 f0 = lerp(float3(max(dielectricF0, reflectivity)), saturate(albedoAO.xyz), metallic);
            float3 fresnel = environmentReflectionFresnel(dot(normal, viewDirection), f0,
                                                            roughness, metallic, reflectivity, transmission);
            float occlusion = sSRParameters.ssaoEnabled != 0
                ? lerp(0.05, 1.0, pow(saturate(ssao.SampleLevel(uv, 0).x), 1.1))
                : 1.0;
            occlusion *= saturate(material.z);
            float3 fallback = environmentReflection(position.xyz, direction, normal, roughness);
            correction = (hit.xyz - fallback) * fresnel * (confidence * occlusion);
        }
    }

    if (sSRParameters.debugMode != 0)
    {
        output.FragColor = float4(1.0 - confidence, confidence, 0.0, 1.0);
        return output;
    }

    if (transmission > 0.0001 && metallic < 0.999)
    {
        float4 medium = gMedium.SampleLevel(uv, 0);
        float3 transmitted = sampleScreenTransmission(
            uv, normal, viewDirection, roughness, ior, max(optical.z, 0.0),
            max(optical.w, 0.0001), medium.xyz, medium.w, sSRParameters,
            uniforms, sceneColor);
        float transmissionFresnel = fresnelSchlick(saturate(dot(normal, viewDirection)),
                                                    float3(dielectricF0)).x;
        float weight = clamp(transmission * (1.0 - transmissionFresnel) *
                             lerp(0.92, 0.55, roughness), 0.0, 0.96);
        output.FragColor = float4(lerp(correction, transmitted, weight), weight);
    }
    else
    {
        output.FragColor = float4(correction, -confidence);
    }
    return output;
}
#endif
