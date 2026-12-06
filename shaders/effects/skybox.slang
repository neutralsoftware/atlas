#if defined(ATLAS_VERTEX)
struct UniformBufferObject
{
    row_major float4x4 projection;
    row_major float4x4 view;
};

struct VertexOutput
{
    [[vk::location(0)]] float3 TexCoords : TEXCOORD0;
    float4 gl_Position : SV_Position;
};

struct VertexInput
{
    [[vk::location(0)]] float3 aPos : TEXCOORD0;
};

[[vk::binding(0, 0)]] ConstantBuffer<UniformBufferObject> uniforms;
[shader("vertex")]
VertexOutput vertexMain(VertexInput input)
{
    VertexOutput output = {};
    output.TexCoords = input.aPos;
    row_major float3x3 _32 = float3x3(uniforms.view[0].xyz, uniforms.view[1].xyz, uniforms.view[2].xyz);
    row_major float4x4 viewNoTranslation = float4x4(float4(_32[0].x, _32[0].y, _32[0].z, 0.0), float4(_32[1].x, _32[1].y, _32[1].z, 0.0), float4(_32[2].x, _32[2].y, _32[2].z, 0.0), float4(0.0, 0.0, 0.0, 1.0));
    float4 pos = mul(float4(input.aPos, 1.0), (mul(viewNoTranslation, uniforms.projection)));
    output.gl_Position = pos.xyww;
    return output;
}
#endif

#if defined(ATLAS_FRAGMENT)
#include "utils/atmosphericSky.slang"

struct FragmentOutput
{
    float4 FragColor : SV_Target0;
};

struct FragmentInput
{
    [[vk::location(0)]] float3 TexCoords : TEXCOORD0;
};

struct SkyboxView
{
    float3 skyboxCameraPosition;
};

[[vk::binding(0, 1)]] ConstantBuffer<AtmosphericSkyParameters> atmosphericSky;
[[vk::binding(1, 1)]] ConstantBuffer<SkyboxView> skyboxView;
[[vk::binding(0, 2)]] SamplerCube skybox;

[shader("fragment")]
FragmentOutput fragmentMain(FragmentInput input)
{
    FragmentOutput output = {};
    float3 direction = normalize(input.TexCoords);
    float3 color = atmosphericSky.enabled != 0
        ? evaluateAtmosphericSkyRadiance(skyboxView.skyboxCameraPosition,
                                         direction, atmosphericSky)
        : skybox.Sample(direction).xyz;
    output.FragColor = float4(color, 1.0);
    return output;
}
#endif
