#if defined(ATLAS_VERTEX)
#include "utils/skinning.slang"

struct UBO
{
    row_major float4x4 model;
    row_major float4x4 view;
    row_major float4x4 projection;
    uint isInstanced;
    uint hasSkin;
};

struct VertexOutput
{
    float4 gl_Position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] nointerpolation float fade : TEXCOORD1;
};

struct VertexInput
{
    [[vk::location(0)]] float3 aPos : TEXCOORD0;
    [[vk::location(2)]] float2 uv : TEXCOORD2;
    [[vk::location(6)]] float4 instanceModel_0 : TEXCOORD6;
    [[vk::location(7)]] float4 instanceModel_1 : TEXCOORD7;
    [[vk::location(8)]] float4 instanceModel_2 : TEXCOORD8;
    [[vk::location(9)]] float4 instanceModel_3 : TEXCOORD9;
    [[vk::location(10)]] uint4 joints : TEXCOORD10;
    [[vk::location(11)]] float4 weights : TEXCOORD11;
};

[[vk::binding(0, 0)]] ConstantBuffer<UBO> uniforms;
[shader("vertex")]
VertexOutput vertexMain(VertexInput input)
{
    VertexOutput output = {};
    row_major float4x4 skin = skinMatrix(input.joints, input.weights, uniforms.hasSkin);
    float4 position = mul(float4(input.aPos, 1.0), skin);
    row_major float4x4 instanceModel = {};
    instanceModel[0] = input.instanceModel_0;
    instanceModel[1] = input.instanceModel_1;
    instanceModel[2] = input.instanceModel_2;
    instanceModel[3] = input.instanceModel_3;
    float fade = instanceModel[0].w;
    instanceModel[0].w = 0.0;
    bool hasInstanceMatrix = abs(instanceModel[3].w) > 0.5;
    if ((uniforms.isInstanced != 0u) && hasInstanceMatrix)
    {
        row_major float4x4 _36 = mul(uniforms.view, uniforms.projection);
        row_major float4x4 _40 = mul(instanceModel, _36);
        float4 _49 = position;
        float4 _50 = mul(_49, _40);
        output.gl_Position = _50;
    }
    else
    {
        row_major float4x4 _58 = mul(uniforms.view, uniforms.projection);
        row_major float4x4 _61 = mul(uniforms.model, _58);
        float4 _66 = position;
        float4 _67 = mul(_66, _61);
        output.gl_Position = _67;
    }
    output.uv = input.uv;
    output.fade = uniforms.isInstanced != 0u ? fade : 0.0;
    return output;
}
#endif

#if defined(ATLAS_FRAGMENT)
struct Mask
{
    float2 scale;
    float2 offset;
    float cutoff;
    float opacity;
};
[[vk::binding(0, 1)]] ConstantBuffer<Mask> mask;
[[vk::binding(0, 2)]] Sampler2D shadowColor;
[shader("fragment")]
void fragmentMain(float4 position : SV_Position, [[vk::location(0)]] float2 uv : TEXCOORD0,
                  [[vk::location(1)]] nointerpolation float fade : TEXCOORD1)
{
    if (fade > 0.0) {
        float noise = frac(52.9829189 * frac(dot(floor(position.xy), float2(0.06711056, 0.00583715))));
        if (fade > 1.0 ? noise >= fade - 1.0 : noise < fade)
            discard;
    }
    float2 coordinate = uv * mask.scale + mask.offset;
    float2 texel = coordinate * 2048.0;
    float2 du = ddx(texel);
    float2 dv = ddy(texel);
    float mip = max(0.0, 0.5 * log2(max(max(dot(du, du), dot(dv, dv)), 1e-8)));
    if (shadowColor.Sample(coordinate).a * mask.opacity * (1.0 + mip * 0.3) < mask.cutoff)
        discard;
}
#endif
