#if defined(ATLAS_VERTEX)
#include "utils/fullscreen.slang"
#endif

#if defined(ATLAS_FRAGMENT)
#include "utils/image.slang"

float mod(float x, float y) { return x - y * floor(x / y); }

struct ColorCorrection
{
    float exposure;
    float contrast;
    float saturation;
    float gamma;
    float temperature;
    float tint;
};

struct PushConstants
{
    int hasBrightTexture;
    int hasDepthTexture;
    int depthIsLinear;
    int hasVolumetricLightTexture;
    int hasVolumetricDepthTexture;
    int hasPositionTexture;
    int hasLUTTexture;
    int hasSSRTexture;
    int TextureType;
    float lutSize;
    int EffectCount;
};

struct Uniforms
{
    row_major float4x4 invProjectionMatrix;
    row_major float4x4 projectionMatrix;
    row_major float4x4 viewMatrix;
    row_major float4x4 invViewMatrix;
    row_major float4x4 lastViewMatrix;
    float nearPlane;
    float farPlane;
    float focusDepth;
    float focusRange;
    int maxMipLevel;
    float deltaTime;
    float time;
};

struct Environment
{
    float3 fogColor;
    float fogIntensity;
    float fogBaseHeight;
    float fogHeightFalloff;
    float fogMaxDistance;
    int orthographic;
    float4 look;
};

static const float2 _165[9] = { float2(-0.00333333341, 0.00333333341), float2(0.0, 0.00333333341), float2(0.00333333341), float2(-0.00333333341, 0.0), float2(0.0), float2(0.00333333341, 0.0), float2(-0.00333333341), float2(0.0, -0.00333333341), float2(0.00333333341, -0.00333333341) };
static const float _171[9] = { -1.0, -1.0, -1.0, -1.0, 9.0, -1.0, -1.0, -1.0, -1.0 };
static const float _311[9] = { 1.0, 1.0, 1.0, 1.0, -8.0, 1.0, 1.0, 1.0, 1.0 };

struct FragmentOutput
{
    float4 FragColor : SV_Target0;
};

struct FragmentInput
{
    [[vk::location(0)]] float2 TexCoord : TEXCOORD0;
};

[[vk::push_constant]] ConstantBuffer<PushConstants> parameters;
[[vk::binding(0, 3)]] cbuffer EffectParameters
{
    int Effects[64];
    float EffectFloat1[64];
    float EffectFloat2[64];
    float EffectFloat3[64];
    float EffectFloat4[64];
    float EffectFloat5[64];
    float EffectFloat6[64];
};
[[vk::binding(1, 1)]] ConstantBuffer<Uniforms> uniforms;
[[vk::binding(0, 1)]] ConstantBuffer<Environment> environment;
[[vk::binding(0, 2)]] Sampler2D Texture;
[[vk::binding(1, 2)]] Sampler2D BrightTexture;
[[vk::binding(3, 2)]] Sampler2D VolumetricLightTexture;
[[vk::binding(8, 2)]] Sampler2D VolumetricDepthTexture;
[[vk::binding(6, 2)]] Sampler2D SSRTexture;
[[vk::binding(4, 2)]] Sampler2D PositionTexture;
[[vk::binding(5, 2)]] Sampler2D LUTTexture;
[[vk::binding(2, 2)]] Sampler2D DepthTexture;

float readSceneDepth(float2 uv)
{
    float4 sample = DepthTexture.Sample(uv);
    return parameters.depthIsLinear == 1 ? sample.w : sample.x;
}

float resolveSceneDistance(float2 uv, float depth)
{
    if (parameters.depthIsLinear == 1)
    {
        return depth > 0.0 ? depth : uniforms.farPlane;
    }
    return length(reconstructViewPos(uv, depth));
}

#include "utils/height_fog.slang"
#include "utils/post_processing.slang"

float3 contrastAdaptiveSharpen(float2 uv, float3 center, float amount)
{
    float2 texel = 1.0 / float2(textureSize(Texture));
    float3 c = center / (1.0 + center);
    float3 n = Texture.Sample(uv + float2(0.0, -texel.y)).rgb;
    float3 w = Texture.Sample(uv + float2(-texel.x, 0.0)).rgb;
    float3 e = Texture.Sample(uv + float2(texel.x, 0.0)).rgb;
    float3 s = Texture.Sample(uv + float2(0.0, texel.y)).rgb;
    n /= 1.0 + n;
    w /= 1.0 + w;
    e /= 1.0 + e;
    s /= 1.0 + s;
    float3 low = min(c, min(min(n, w), min(e, s)));
    float3 high = max(c, max(max(n, w), max(e, s)));
    float3 headroom = sqrt(saturate(min(low, 1.0 - high) / max(high, 1e-4)));
    float3 weight = headroom * (-1.0 / lerp(8.0, 4.6, saturate(amount)));
    float3 result = saturate((c + (n + w + e + s) * weight) / (1.0 + 4.0 * weight));
    return result / max(1.0 - result, 1e-3);
}

[shader("fragment")]
FragmentOutput fragmentMain(FragmentInput input, float4 gl_FragCoord : SV_Position)
{
    FragmentOutput output = {};
    float2 param = input.TexCoord;
    float4 color = sampleColor(param);
    if (environment.look.w > 0.0)
        color.rgb = contrastAdaptiveSharpen(input.TexCoord, color.rgb, environment.look.w);
    float depth = 1.0;
    if (parameters.hasDepthTexture == 1)
    {
        depth = readSceneDepth(input.TexCoord);
    }
    float2 param_1 = input.TexCoord;
    float param_2 = depth;
    float3 viewPos = reconstructViewPos(param_1, param_2);
    float _distance = parameters.hasDepthTexture == 1
        ? resolveSceneDistance(input.TexCoord, depth)
        : uniforms.farPlane;
    bool useMotionBlur = false;
    float motionBlurSize = 0.0;
    float motionBlurSeparation = 0.0;
    for (int i = 0; i < parameters.EffectCount; i++)
    {
        if (Effects[i] == 6)
        {
            useMotionBlur = true;
            motionBlurSize = EffectFloat1[i];
            motionBlurSeparation = EffectFloat2[i];
        }
    }
    for (int i_1 = 0; i_1 < parameters.EffectCount; i_1++)
    {
        if (Effects[i_1] == 2)
        {
            color = sharpen(Texture, input.TexCoord);
        }
        else
        {
            if (Effects[i_1] == 3)
            {
                float radius = EffectFloat1[i_1];
                float param_3 = radius;
                color = blur(Texture, param_3, input.TexCoord);
            }
            else
            {
                if (Effects[i_1] == 4)
                {
                    color = edgeDetection(Texture, input.TexCoord);
                }
            }
        }
    }
    bool antialias = parameters.depthIsLinear != 1 && environment.look.w <= 0.0;
    for (int effect = 0; effect < parameters.EffectCount; ++effect)
        antialias = antialias && (Effects[effect] == 5 || Effects[effect] == 6);
    if (antialias)
    {
        color = applyFXAA(Texture, input.TexCoord);
    }
    float4 param_5 = composeSSR(color, input.TexCoord);
    float4 _2637 = applyColorEffects(param_5, gl_FragCoord);
    color = _2637;
    if (parameters.hasDepthTexture == 1)
    {
        float depthValue = readSceneDepth(input.TexCoord);
        float param_6 = depthValue;
        float linearDepth = parameters.depthIsLinear == 1
            ? param_6
            : LinearizeDepth(param_6);
        float coc = clamp(abs(linearDepth - uniforms.focusDepth) / uniforms.focusRange, 0.0, 1.0);
        float mip = (coc * float(uniforms.maxMipLevel)) * 1.20000005;
        float4 param_7 = Texture.SampleLevel(input.TexCoord, mip);
        float4 _2676 = applyColorEffects(param_7, gl_FragCoord);
        float3 blurred = _2676.xyz;
        float3 sharp = color.xyz;
        float4 param_8 = color;
        color = param_8;
    }
    else
    {
        float4 param_9 = color;
        color = param_9;
    }
    float4 hdrColor;
    if (useMotionBlur)
    {
        float2 param_10 = input.TexCoord;
        float param_11 = motionBlurSize;
        float param_12 = motionBlurSeparation;
        float4 param_13 = color;
        float4 motionBlurred = applyMotionBlur(param_10, param_11, param_12, param_13);
        hdrColor = motionBlurred;
    }
    else
    {
        float2 param_14 = input.TexCoord;
        float4 param_15 = color;
        hdrColor = composeLighting(param_14, param_15);
    }
    if (parameters.hasDepthTexture == 1 && parameters.hasVolumetricLightTexture == 0 &&
        environment.fogIntensity > 0.0)
    {
        float3 rayVS = environment.orthographic != 0 ? float3(0.0, 0.0, -1.0)
                                                    : normalize(reconstructViewPos(input.TexCoord, 0.5));
        float rayY = mul(float4(rayVS, 0.0), uniforms.invViewMatrix).y;
        float cameraHeight = mul(float4(0.0, 0.0, 0.0, 1.0), uniforms.invViewMatrix).y;
        float distance = environment.orthographic != 0 && parameters.depthIsLinear == 0
            ? abs(viewPos.z) : _distance;
        float fogDistance = min(distance, max(environment.fogMaxDistance, 0.0));
        float opticalDepth = environment.fogIntensity * heightFogIntegral(
            cameraHeight, rayY, fogDistance, environment.fogBaseHeight, max(environment.fogHeightFalloff, 0.0));
        hdrColor.xyz = lerp(hdrColor.xyz, environment.fogColor, 1.0 - exp(-opticalDepth));
    }
    float4 param_16 = hdrColor;
    hdrColor = mapToLUT(param_16);
    float3 param_17 = hdrColor.xyz;
    float3 _2744 = acesToneMapping(param_17, environment.look.xyz);
    hdrColor.x = _2744.x;
    hdrColor.y = _2744.y;
    hdrColor.z = _2744.z;
    output.FragColor = float4(hdrColor.xyz, 1.0);
    return output;
}
#endif
