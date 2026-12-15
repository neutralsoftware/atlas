struct ProbeSpace {
    float3 origin;
    float _pad0;
    float3 spacing;
    float _pad1;
    float3 probeCount;
    float _pad2;
    float4 debugColor;
    float4 atlasParams;
};

struct RaytracingSettings {
    uint raysPerProbe;
    float maxRayDistance;
    float normalBias;
    float hysteresis;
    uint frameIndex;
    uint probeUpdateOffset;
    uint probeUpdateStride;
    uint probeUpdateCount;
    float3 probeScroll;
};

[[vk::binding(0, 1)]] StructuredBuffer<float4> probeRadiance;
[[vk::binding(1, 0)]] ConstantBuffer<ProbeSpace> ps;
[[vk::binding(2, 0)]] ConstantBuffer<RaytracingSettings> rt;
[[vk::binding(0, 2)]] RWTexture2D<float4> outTexture;
[[vk::binding(1, 2)]] Texture2D<float4> prevTexture;
[[vk::binding(2, 2)]] RWTexture2D<float4> outDistance;
[[vk::binding(3, 2)]] Texture2D<float4> prevDistance;

float3 octDecode(float2 encoded) {
    float3 normal = float3(encoded.x, encoded.y,
                           1.0 - abs(encoded.x) - abs(encoded.y));
    if (normal.z < 0.0) {
        normal.xy = (1.0 - abs(normal.yx)) *
                    float2(normal.x >= 0.0 ? 1.0 : -1.0,
                           normal.y >= 0.0 ? 1.0 : -1.0);
    }
    return normalize(normal);
}

#include "ddgi_sampling.slang"

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 dispatchThreadID : SV_DispatchThreadID) {
    uint border = uint(ps.atlasParams.x);
    uint innerResolution = uint(ps.atlasParams.y);
    uint probesPerRow = uint(ps.atlasParams.z);
    uint totalProbes = uint(ps.atlasParams.w);
    uint tileResolution = innerResolution + border * 2u;
    uint activeProbe = dispatchThreadID.x / max(tileResolution, 1u);
    if (tileResolution == 0 || activeProbe >= rt.probeUpdateCount ||
        dispatchThreadID.y >= tileResolution) {
        return;
    }
    uint stride = max(rt.probeUpdateStride, 1u);
    uint probeIndex = (rt.probeUpdateOffset % stride) + activeProbe * stride;
    if (probeIndex >= totalProbes) {
        return;
    }
    uint localX = dispatchThreadID.x - activeProbe * tileResolution;
    uint localY = dispatchThreadID.y;
    uint2 pixel = uint2((probeIndex % probesPerRow) * tileResolution + localX,
                        (probeIndex / probesPerRow) * tileResolution + localY);
    uint width, height;
    outTexture.GetDimensions(width, height);
    if (pixel.x >= width || pixel.y >= height) {
        return;
    }
    int2 inner = int2(localX, localY) - int(border);
    int resolution = int(innerResolution);
    if (inner.x < 0 || inner.x >= resolution) {
        inner.x = inner.x < 0 ? -inner.x - 1 : 2 * resolution - inner.x - 1;
        inner.y = resolution - inner.y - 1;
    }
    if (inner.y < 0 || inner.y >= resolution) {
        inner.y = inner.y < 0 ? -inner.y - 1 : 2 * resolution - inner.y - 1;
        inner.x = resolution - inner.x - 1;
    }
    inner = clamp(inner, int2(0), int2(resolution - 1));
    float2 encoded = (float2(inner) + 0.5) /
                     float(max(innerResolution, 1u)) * 2.0 - 1.0;
    float3 direction = octDecode(encoded);
    uint raysPerProbe = max(rt.raysPerProbe, 1u);
    float3 radiance = 0.0;
    float weightSum = 0.0;
    float distanceWeightSum = 0.0;
    float distanceSum = 0.0;
    float distanceSquaredSum = 0.0;
    uint backfaces = 0u;
    for (uint rayIndex = 0; rayIndex < raysPerProbe; ++rayIndex) {
        float3 rayDirection = sphericalFibonacci(rayIndex, raysPerProbe,
                                                 rt.frameIndex);
        float weight = max(dot(direction, rayDirection), 0.0);
        float4 sample = probeRadiance[probeIndex * raysPerProbe + rayIndex];
        if (!all(isfinite(sample)))
            continue;
        weightSum += weight;
        float distance = clamp(abs(sample.w), 0.0, rt.maxRayDistance);
        if (sample.w < 0.0) {
            backfaces++;
        } else {
            radiance += max(sample.xyz, 0.0) * weight;
        }
        float distanceWeight = pow(weight, 16.0);
        distanceSum += distance * distanceWeight;
        distanceSquaredSum += distance * distance * distanceWeight;
        distanceWeightSum += distanceWeight;
    }
    float3 irradiance = weightSum > 1e-6
                            ? radiance * (3.14159265359 / weightSum)
                            : 0.0;
    float2 distanceMoments = distanceWeightSum > 1e-6
                                 ? float2(distanceSum, distanceSquaredSum) /
                                       distanceWeightSum
                                 : float2(rt.maxRayDistance,
                                          rt.maxRayDistance * rt.maxRayDistance);
    uint2 historyPixel = pixel;
    bool validHistory = true;
    if (any(rt.probeScroll != 0.0)) {
        uint3 counts = max(uint3(ps.probeCount), uint3(1));
        int3 coord = int3(probeIndex % counts.x, (probeIndex / counts.x) % counts.y,
                          probeIndex / (counts.x * counts.y)) + int3(rt.probeScroll);
        validHistory = all(coord >= 0) && all(coord < int3(counts));
        if (validHistory) {
            uint index = coord.x + counts.x * (coord.y + counts.y * coord.z);
            historyPixel = uint2(index % probesPerRow, index / probesPerRow) * tileResolution
                         + uint2(localX, localY);
        }
    }
    float4 previous = validHistory ? prevTexture.Load(int3(historyPixel, 0)) : float4(0.0);
    float history = rt.frameIndex < stride || previous.w <= 0.0
                        ? 0.0 : min(clamp(rt.hysteresis, 0.0, 0.995),
                                    float(rt.frameIndex / stride) / float(rt.frameIndex / stride + 1u));
    float validity = 1.0 - smoothstep(0.1, 0.3, float(backfaces) / float(raysPerProbe));
    if (validity < saturate(previous.w))
        history = min(history, 0.35);
    validity = lerp(validity, saturate(previous.w), history);
    float3 previousIrradiance = previous.xyz;
    float2 previousMoments = prevDistance.Load(int3(historyPixel, 0)).xy;
    if (!all(isfinite(previousIrradiance)))
        previousIrradiance = irradiance;
    if (!all(isfinite(previousMoments)))
        previousMoments = distanceMoments;
    outTexture[pixel] = float4(lerp(irradiance, previousIrradiance, history), validity);
    outDistance[pixel] = float4(lerp(distanceMoments, previousMoments, history),
                                0.0, 1.0);
}
