struct GlobalCloudParameters
{
    float4 layer;
    float4 weather;
    float3 windOffset;
    int enabled;
};

float cloudHash(int3 p)
{
    uint3 v = uint3(p) * uint3(1597334677u, 3812015801u, 2798796415u);
    uint h = (v.x ^ v.y ^ v.z) * 2246822519u;
    return float((h ^ (h >> 16)) & 65535u) / 65535.0;
}

float cloudNoise(float3 p)
{
    int3 i = int3(floor(p));
    float3 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float4 taps0 = float4(cloudHash(i), cloudHash(i + int3(1, 0, 0)),
                          cloudHash(i + int3(0, 1, 0)), cloudHash(i + int3(1, 1, 0)));
    float4 taps1 = float4(cloudHash(i + int3(0, 0, 1)), cloudHash(i + int3(1, 0, 1)),
                          cloudHash(i + int3(0, 1, 1)), cloudHash(i + int3(1, 1, 1)));
    float4 taps = lerp(taps0, taps1, f.z);
    return lerp(lerp(taps.x, taps.y, f.x), lerp(taps.z, taps.w, f.x), f.y);
}

float cloudCoverage(float2 position, GlobalCloudParameters clouds)
{
    float3 uv = float3((position - clouds.windOffset.xz) / (clouds.layer.y * 6.0), 0.0);
    float weather = cloudNoise(uv) * 0.72 + cloudNoise(uv * 2.31 + 17.0) * 0.28;
    float threshold = lerp(1.0, 0.05, clouds.weather.x);
    return smoothstep(threshold - 0.05, threshold + 0.26, weather);
}

float globalCloudDensity(float3 position, GlobalCloudParameters clouds, bool detail)
{
    float h = (position.y - clouds.layer.x) / clouds.layer.y;
    if (h <= 0.0 || h >= 1.0)
        return 0.0;
    float cover = cloudCoverage(position.xz, clouds);
    float profile = smoothstep(0.0, 0.14, h) *
                    (1.0 - smoothstep(lerp(0.40, 0.82, cover), 1.0, h));
    if (cover * profile < 0.01)
        return 0.0;
    float3 p = (position - clouds.windOffset) / clouds.layer.y;
    float billows = cloudNoise(p * 2.8);
    float erosion = detail ? (1.0 - cloudNoise(p * 10.1 + 11.0)) * 0.16 : 0.08;
    return saturate((cover * 0.85 + billows * 0.55 - 0.43 - erosion) * 2.1) *
           profile * clouds.layer.z;
}

float globalCloudShadow(float3 position, float3 direction, GlobalCloudParameters clouds)
{
    if (clouds.enabled == 0 || clouds.weather.y <= 0.0 || direction.y <= 0.015 ||
        position.y >= clouds.layer.x + clouds.layer.y)
        return 1.0;
    float t = max(clouds.layer.x + clouds.layer.y * 0.45 - position.y, 0.0) / direction.y;
    float density = globalCloudDensity(position + direction * t, clouds, false);
    float fade = 1.0 - smoothstep(clouds.layer.w * 0.65, clouds.layer.w, t);
    return 1.0 - clouds.weather.y * fade * (1.0 - exp(-density * 2.4));
}
