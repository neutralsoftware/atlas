#pragma once

struct TerrainParameters
{
    float2 textureRepeat;
};

float4 shadeTerrain(float2 uv, TerrainParameters terrain, Sampler2D surface)
{
    return surface.Sample(uv * terrain.textureRepeat);
}
