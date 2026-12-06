float heightFogIntegral(float originHeight, float rayY, float distance,
                        float baseHeight, float falloff)
{
    float h0 = originHeight - baseHeight;
    float h1 = h0 + rayY * distance;
    float low = min(h0, h1);
    float high = max(h0, h1);
    float span = high - low;
    if (falloff <= 0.0 || high <= 0.0)
        return distance;
    if (span * falloff < 0.001)
        return distance * exp(-max(0.5 * (low + high), 0.0) * falloff);

    float above = high - max(low, 0.0);
    float below = max(-low, 0.0);
    float x = above * falloff;
    float average = x < 0.001 ? 1.0 - 0.5 * x : (1.0 - exp(-x)) / x;
    return distance * (below + above * exp(-max(low, 0.0) * falloff) * average) / span;
}
