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
    int waterEnabled;
    float waterLevel;
    float waterTime;
    float waterShadowScale;
    float waterShadowBias;
    row_major float4x4 waterShadowMatrix;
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
[[vk::binding(6, 2)]] Sampler2D waterShadow;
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

float2 streamGradient(int2 cell)
{
    uint h = asuint(cell.x) * 0x9e3779b9u + asuint(cell.y) * 0x85ebca6bu;
    h = (h ^ (h >> 16)) * 0x7feb352du;
    h = (h ^ (h >> 15)) * 0x846ca68bu;
    h ^= h >> 16;
    float2 g = float2(h & 65535u, h >> 16) / 32768.0 - 1.0;
    return g * rsqrt(max(dot(g, g), 0.001));
}

float3 streamCorner(int2 cell, float2 delta)
{
    float2 g = streamGradient(cell);
    float v = dot(g, delta);
    float w = max(0.5 - dot(delta, delta), 0.0);
    float w3 = w * w * w;
    return w3 * float3(w * v, w * g - 8.0 * v * delta);
}

float3 streamNoise(float2 p)
{
    int2 cell = int2(floor(p + (p.x + p.y) * 0.3660254));
    float2 a = p - float2(cell) + float(cell.x + cell.y) * 0.211324865;
    int2 step = a.x > a.y ? int2(1, 0) : int2(0, 1);
    return 70.0 * (streamCorner(cell, a) +
                   streamCorner(cell + step, a - float2(step) + 0.211324865) +
                   streamCorner(cell + 1, a - 0.57735027));
}

float2 riverSlope(float2 p, float t, float distance, float depth)
{
    float3 eddy = streamNoise(p * 0.58 + float2(0.0, -0.11 * t));
    float2 drift = float2(eddy.z, -eddy.y) * 0.068;
    float2 flow = p + drift - float2(-0.22, 0.49) * t;
    float3 current = streamNoise(flow * 0.72 + drift);
    float3 swell = streamNoise(flow * float2(1.42, 1.78) + current.x * 0.28);
    float2 q = float2(dot(p, float2(0.8, -0.6)), dot(p, float2(0.6, 0.8)));
    float3 chop = streamNoise(q * float2(2.75, 3.85) + drift * 1.45 -
                               float2(-1.05, 1.48) * t + swell.x * 0.22);
    float2 crossSlope = float2(0.8 * chop.y + 0.6 * chop.z, -0.6 * chop.y + 0.8 * chop.z);
    float detailFade = 1.0 - smoothstep(2.5, 11.0, distance);
    float2 detail = detailFade > 0.0
        ? streamNoise(p * 9.5 + float2(0.55, -2.95) * t + chop.x * 0.25).yz * detailFade
        : float2(0.0);
    float2 slope = current.yz * 0.018 + swell.yz * float2(0.040, 0.056)
                 + crossSlope * 0.028 * (1.0 - smoothstep(6.0, 26.0, distance))
                 + detail * 0.018;
    float roughness = (0.94 + 0.52 * eddy.x) * smoothstep(0.0, 0.16, depth);
    return slope * roughness * (1.0 - 0.68 * smoothstep(16.0, 74.0, distance));
}

float4 riverReflection(float3 origin, float3 direction)
{
    float4 start = mul(mul(float4(origin, 1.0), uniforms.view), uniforms.projection);
    float4 slope = mul(mul(float4(direction, 0.0), uniforms.view), uniforms.projection);
    float previous = 0.0;
    float t = .09;
    for (int i = 0; i < 16; ++i)
    {
        float4 clip = start + t * slope;
        if (clip.w <= 0.0)
            break;
        float2 uv = projectScreen(clip);
        if (any(uv <= 0.0) || any(uv >= 1.0))
            break;
        float4 hit = gPosition.SampleLevel(uv, 0);
        if (hit.w < 1.0 && hit.y > origin.y &&
            mul(float4(hit.xyz, 1.0), uniforms.view).z > -clip.w)
        {
            for (int k = 0; k < 3; ++k)
            {
                float mid = (previous + t) * 0.5;
                float4 test = start + mid * slope;
                float2 st = projectScreen(test);
                float4 candidate = gPosition.SampleLevel(st, 0);
                if (candidate.w < 1.0 && candidate.y > origin.y &&
                    mul(float4(candidate.xyz, 1.0), uniforms.view).z > -test.w)
                {
                    uv = st;
                    hit = candidate;
                    t = mid;
                }
                else
                    previous = mid;
            }
            float2 border = min(uv, 1.0 - uv);
            float fade = smoothstep(.0, .045, min(border.x, border.y));
            float miss = length(hit.xyz - origin - direction * t);
            float confidence = 1.0 - smoothstep(.2 + .12 * t, 1.0 + .6 * t, miss);
            float2 footprint = float2(.0016, .0028) * (1.0 + saturate(t * .1));
            float3 color = sceneColor.SampleLevel(uv, 0).rgb * 0.4;
            color += (sceneColor.SampleLevel(uv + footprint, 0).rgb +
                      sceneColor.SampleLevel(uv - footprint, 0).rgb +
                      sceneColor.SampleLevel(uv + float2(footprint.x, -footprint.y), 0).rgb +
                      sceneColor.SampleLevel(uv + float2(-footprint.x, footprint.y), 0).rgb) * .15;
            return float4(color, fade * confidence);
        }
        previous = t;
        t = t * 1.42 + .075;
    }
    return 0.0;
}

float streamSun(float3 surface)
{
    if (sSRParameters.waterShadowScale <= 0.0)
        return 1.0;
    float4 clip = mul(float4(surface, 1.0), sSRParameters.waterShadowMatrix);
    float3 shadow = clip.xyz / clip.w;
    float2 uv = shadow.xy * float2(.5, -.5) + .5;
    float border = min(min(uv.x, uv.y), min(1.0 - uv.x, 1.0 - uv.y));
    if (border <= 0.0 || shadow.z <= 0.0 || shadow.z >= 1.0)
        return 1.0;
    uint w, h;
    waterShadow.GetDimensions(w, h);
    float2 texel = 1.0 / float2(w, h);
    float2 pixel = uv * sSRParameters.waterShadowScale / texel - .5;
    float2 f = frac(pixel);
    float light = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        float2 corner = float2(i & 1, i >> 1);
        float2 tap = (floor(pixel) + corner + .5) * texel;
        float2 weight = lerp(1.0 - f, f, corner);
        tap = clamp(tap, .5 * texel, sSRParameters.waterShadowScale - .5 * texel);
        light += weight.x * weight.y * float(shadow.z - sSRParameters.waterShadowBias <= waterShadow.SampleLevel(tap, 0).x);
    }
    return lerp(1.0, light, smoothstep(.0, .08, border));
}

float4 clearWater(float2 uv, float3 bed)
{
    float level = sSRParameters.waterLevel;
    float depth = level - bed.y;
    float3 eye = uniforms.cameraPosition;
    float3 surface = lerp(bed, eye, depth / (eye.y - bed.y));
    float3 view = normalize(eye - surface);
    float path = length(eye - surface);
    float2 slope = riverSlope(surface.xz, sSRParameters.waterTime, path, depth);
    float3 n = normalize(float3(-slope.x, 1.0, -slope.y));
    float3 ray = refract(-view, n, 1.0 / 1.333);
    float thickness = depth / max(-ray.y, 0.1);
    float4 clip = mul(mul(float4(surface + ray * thickness, 1.0), uniforms.view), uniforms.projection);
    float2 offset = projectScreen(clip) - uv;
    float2 sampleUV = uv + offset * rsqrt(1.0 + 95.0 * dot(offset, offset));
    float4 hit = gPosition.SampleLevel(saturate(sampleUV), 0);
    float shore = all(isfinite(hit)) && hit.w < 1.0 ? smoothstep(.0, .2, level - hit.y) : 0.0;
    float2 edge = min(sampleUV, 1.0 - sampleUV);
    sampleUV = lerp(uv, sampleUV, shore * smoothstep(.0, .035, min(edge.x, edge.y)));
    float3 bottom = sceneColor.SampleLevel(sampleUV, 0).rgb * 0.78;
    float sun = streamSun(surface);
    float3 through = bottom * exp(-float3(0.95, 0.74, 0.56) * thickness);
    float3 caustic = streamNoise((bed.xz + slope * 0.22) * 2.9 - float2(0.22, 0.68) * sSRParameters.waterTime);
    float causticBand = exp(-0.85 * dot(caustic.yz, caustic.yz));
    through *= 0.72 + sun * 1.15 * causticBand * causticBand;
    float3 reflected = reflect(-view, n);
    float3 sky = environmentReflection(surface, reflected, n, 0.025);
    float4 reflection = sSRParameters.reflectionsEnabled != 0 && reflected.y > 0.0
        ? riverReflection(surface, reflected) : float4(0.0);
    if (sSRParameters.environmentEnabled != 0 && globalClouds.enabled != 0 &&
        atmosphericSky.enabled != 0 && reflected.y > 0.025)
    {
        float midHeight = globalClouds.layer.x + 0.46 * globalClouds.layer.y;
        float lengthToCloud = (midHeight - surface.y) / reflected.y;
        float opacity = 1.0 - exp(-2.2 * viewCloudDensity(surface, reflected, lengthToCloud, globalClouds, 0.12));
        float scatter = 0.16 + 0.08 * cloudPhase(dot(reflected, atmosphericSky.sunDirectionIntensity.xyz), 0.58);
        float3 cloud = atmosphericSky.sunColorSize.xyz * atmosphericSky.sunDirectionIntensity.w * scatter;
        sky = lerp(sky, cloud, opacity);
    }
    float skyWeight = smoothstep(0.04, 0.42, reflected.y);
    float skyGain = atmosphericSky.enabled != 0 ? lerp(0.28, 1.45, skyWeight) : 1.0;
    float3 skyTint = lerp(float3(0.76, 0.84, 0.94), float3(0.96, 0.98, 1.0), skyWeight);
    float3 light = lerp(sky * skyGain * skyTint, reflection.rgb * 1.05, reflection.a * 0.94);
    light *= 0.76 + sun * 0.24;
    if (atmosphericSky.enabled != 0)
    {
        float specular = saturate(dot(reflected, atmosphericSky.sunDirectionIntensity.xyz));
        light += atmosphericSky.sunColorSize.xyz * atmosphericSky.sunDirectionIntensity.w *
                 (pow(specular, 900.0) * 45.0 + pow(specular, 64.0) * 2.2) * sun;
    }
    float cosine = saturate(dot(view, n));
    float transmittedCosine = sqrt(1.0 - (1.0 - cosine * cosine) / (1.333 * 1.333));
    float rs = (cosine - 1.333 * transmittedCosine) / (cosine + 1.333 * transmittedCosine);
    float rp = (1.333 * cosine - transmittedCosine) / (1.333 * cosine + transmittedCosine);
    float fresnel = saturate(0.06 + 0.94 * 0.5 * (rs * rs + rp * rp));
    float coverage = smoothstep(0.0, 0.045, depth);
    return float4(lerp(through, light, fresnel) * coverage, coverage);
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
    if (sSRParameters.waterEnabled != 0 && uniforms.orthographic == 0 &&
        uniforms.cameraPosition.y > sSRParameters.waterLevel && position.y < sSRParameters.waterLevel)
    {
        output.FragColor = clearWater(uv, position.xyz);
        return output;
    }
    float4 material = gMaterial.SampleLevel(uv, 0);
    float metallic = saturate(material.x);
    float roughness = saturate(material.y);
    float reflectivity = saturate(material.w);
    if (sSRParameters.transmissionEnabled == 0 && (sSRParameters.reflectionsEnabled == 0 || roughness >= sSRParameters.maxRoughness || (metallic <= 0.0 && reflectivity <= 0.0)))
    {
        if (sSRParameters.debugMode != 0)
            output.FragColor = float4(1.0, 0.0, 0.0, 1.0);
        return output;
    }
    float4 optical = sSRParameters.transmissionEnabled != 0 ? gOptical.SampleLevel(uv, 0) : float4(0.0, 1.5, 0.0, 1.0);
    float ior = sSRParameters.transmissionEnabled != 0 && optical.y > 1.001 ? optical.y : 1.5;
    float transmission = sSRParameters.transmissionEnabled != 0 ? saturate(optical.x) : 0.0;
    if (sSRParameters.debugMode == 0 && transmission <= 0.0001 && (sSRParameters.reflectionsEnabled == 0 || roughness >= sSRParameters.maxRoughness || (metallic <= 0.0 && reflectivity <= 0.0)))
        return output;
    normal *= rsqrt(normalSq);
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
