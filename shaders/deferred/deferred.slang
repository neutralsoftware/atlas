#if defined(ATLAS_VERTEX)
#include "utils/skinning.slang"

struct UBO
{
    row_major float4x4 model;
    row_major float4x4 view;
    row_major float4x4 projection;
    uint isInstanced;
    uint hasSkin;
    float3 windField;
    uint varyFoliageColor;
};

struct VertexOutput
{
    [[vk::location(0)]] float4 outColor : TEXCOORD0;
    [[vk::location(9)]] float4 vegetationTint : TEXCOORD9;
    [[vk::location(1)]] float2 TexCoord : TEXCOORD1;
    [[vk::location(2)]] float3 Normal : TEXCOORD2;
    [[vk::location(3)]] float3 FragPos : TEXCOORD3;
    [[vk::location(4)]] float3 TBN_0 : TEXCOORD4;
    [[vk::location(5)]] float3 TBN_1 : TEXCOORD5;
    [[vk::location(6)]] float3 TBN_2 : TEXCOORD6;
    [[vk::location(7)]] float4 textureUvOffsets : TEXCOORD7;
    [[vk::location(8)]] float2 aoUvOffset : TEXCOORD8;
    [[vk::location(10)]] nointerpolation float dissolve : TEXCOORD10;
    float4 gl_Position : SV_Position;
};

struct VertexInput
{
    [[vk::location(0)]] float3 aPos : TEXCOORD0;
    [[vk::location(1)]] float4 aColor : TEXCOORD1;
    [[vk::location(2)]] float2 aTexCoord : TEXCOORD2;
    [[vk::location(3)]] float3 aNormal : TEXCOORD3;
    [[vk::location(4)]] float3 aTangent : TEXCOORD4;
    [[vk::location(5)]] float3 aBitangent : TEXCOORD5;
    [[vk::location(6)]] float4 instanceModel_0 : TEXCOORD6;
    [[vk::location(7)]] float4 instanceModel_1 : TEXCOORD7;
    [[vk::location(8)]] float4 instanceModel_2 : TEXCOORD8;
    [[vk::location(9)]] float4 instanceModel_3 : TEXCOORD9;
    [[vk::location(10)]] uint4 joints : TEXCOORD10;
    [[vk::location(11)]] float4 weights : TEXCOORD11;
    [[vk::location(12)]] float4 textureUvOffsets : TEXCOORD12;
    [[vk::location(13)]] float2 aoUvOffset : TEXCOORD13;
};

[[vk::binding(0, 0)]] ConstantBuffer<UBO> uniforms;
[shader("vertex")]
VertexOutput vertexMain(VertexInput input)
{
    VertexOutput output = {};
    row_major float4x4 skin = skinMatrix(input.joints, input.weights, uniforms.hasSkin);
    float4 position = mul(float4(input.aPos, 1.0), skin);
    row_major float3x3 TBN = {};
    row_major float4x4 instanceModel = {};
    instanceModel[0] = input.instanceModel_0;
    instanceModel[1] = input.instanceModel_1;
    instanceModel[2] = input.instanceModel_2;
    instanceModel[3] = input.instanceModel_3;
    output.dissolve = uniforms.isInstanced != 0u ? instanceModel[0].w : 0.0;
    instanceModel[0].w = 0.0;
    row_major float4x4 finalModel;
    bool hasInstanceMatrix = abs(instanceModel[3].w) > 0.5;
    if ((uniforms.isInstanced != 0u) && hasInstanceMatrix)
    {
        finalModel = instanceModel;
    }
    else
    {
        finalModel = uniforms.model;
    }
    float4 worldPos = mul(position, finalModel);
    output.outColor = input.aColor;
    output.vegetationTint = float4(1.0, 1.0, 1.0, 0.0);
    if (uniforms.isInstanced != 0u && any(uniforms.windField.xy != 0.0))
    {
        float2 root = finalModel[3].xz;
        float height = max(worldPos.y - finalModel[3].y, 0.0);
        if (uniforms.varyFoliageColor != 0u)
        {
            float macro = sin(dot(root, float2(0.085, 0.052))) * 0.5 + sin(dot(root, float2(-0.041, 0.097))) * 0.5;
            float clump = sin(dot(root, float2(0.41, 0.23))) * 0.5 + sin(dot(root, float2(0.15, -0.37))) * 0.5;
            float age = frac(sin(dot(root, float2(13.13, 35.17))) * 4813.32);
            float warmth = saturate(0.38 + 0.28 * macro + 0.24 * clump + 0.34 * age);
            float base = lerp(0.74, 1.0, smoothstep(0.0, 0.28, height));
            float rootAo = lerp(0.55, 1.0, smoothstep(0.0, 0.30, height));
            output.vegetationTint.w = 1.0 + rootAo;
            output.vegetationTint.xyz = lerp(float3(0.66, 0.84, 0.68), float3(1.18, 1.05, 0.58), warmth)
                                  * (base * (0.86 + age * 0.24));
        }
        float time = uniforms.windField.z;
        float gust = sin(dot(root, float2(0.39, 0.21)) - time * 1.8);
        float flutter = sin(dot(root, float2(1.7, -0.83)) - time * 4.3);
        worldPos.xz += uniforms.windField.xy * height * saturate(height * 2.0)
                     * (0.55 + 0.35 * gust + 0.1 * flutter);
    }
    output.FragPos = worldPos.xyz;
    output.gl_Position = mul(worldPos, (mul(uniforms.view, uniforms.projection)));
    output.TexCoord = input.aTexCoord;
    output.textureUvOffsets = input.textureUvOffsets;
    output.aoUvOffset = input.aoUvOffset;
    row_major float4x4 combined = finalModel;
    if (uniforms.hasSkin != 0u)
        combined = mul(skin, finalModel);
    float3 x = combined[0].xyz;
    float3 y = combined[1].xyz;
    float3 z = combined[2].xyz;
    float3 cofactorX = cross(y, z);
    float determinant = dot(x, cofactorX);
    float3 normal = determinant == 0.0
        ? mul(float3x3(x, y, z), input.aNormal)
        : mul(input.aNormal, float3x3(cofactorX, cross(z, x), cross(x, y))) *
            (determinant < 0.0 ? -1.0 : 1.0);
    output.Normal = normalize(normal);
    float3 N = output.Normal;
    float3 T = mul(float4(input.aTangent, 0.0), combined).xyz;
    T = normalize(T - N * dot(T, N));
    float3 B = mul(float4(input.aBitangent, 0.0), combined).xyz;
    B = cross(N, T) * (dot(cross(N, T), B) < 0.0 ? -1.0 : 1.0);
    TBN = float3x3(float3(T), float3(B), float3(N));
    output.TBN_0 = TBN[0];
    output.TBN_1 = TBN[1];
    output.TBN_2 = TBN[2];
    return output;
}
#endif

#if defined(ATLAS_FRAGMENT)
struct UBO
{
    int4 textureTypes[16];
    int textureCount;
    uint useTexture;
    uint useColor;
    float3 cameraPosition;
    float normalMapStrength;
    uint useNormalMap;
    float2 textureScale;
    float2 textureOffset;
    float alphaCutoff;
    float albedoAlpha;
    float3 detailNormal;
};

struct MaterialPush
{
    float3 albedo;
    float metallic;
    float roughness;
    float ao;
    float reflectivity;
    float transmittance;
    float ior;
    float abbeNumber;
    float3 attenuationColor;
    float attenuationDistance;
    float isVolume;
    float volumeDensity;
    float3 volumeAbsorptionColor;
    float volumeAbsorptionStrength;
    float3 volumeScatteringColor;
    float volumeScatteringStrength;
    float3 emissiveColor;
    float emissiveIntensity;
};

struct FragmentOutput
{
    float4 gPosition : SV_Target0;
    float4 gNormal : SV_Target1;
    float4 gAlbedoSpec : SV_Target2;
    float4 gMaterial : SV_Target3;
    float4 gOptical : SV_Target4;
    float4 gMedium : SV_Target5;
    float4 gEmission : SV_Target6;
};

struct FragmentInput
{
    [[vk::location(0)]] float4 outColor : TEXCOORD0;
    [[vk::location(9)]] float4 vegetationTint : TEXCOORD9;
    [[vk::location(1)]] float2 TexCoord : TEXCOORD1;
    [[vk::location(2)]] float3 Normal : TEXCOORD2;
    [[vk::location(3)]] float3 FragPos : TEXCOORD3;
    [[vk::location(4)]] float3 TBN_0 : TEXCOORD4;
    [[vk::location(5)]] float3 TBN_1 : TEXCOORD5;
    [[vk::location(6)]] float3 TBN_2 : TEXCOORD6;
    [[vk::location(7)]] float4 textureUvOffsets : TEXCOORD7;
    [[vk::location(8)]] float2 aoUvOffset : TEXCOORD8;
    [[vk::location(10)]] nointerpolation float dissolve : TEXCOORD10;
};

float4 sampleTextureAt(int  textureIndex, float2  uv, Sampler2D texture1, Sampler2D texture2, Sampler2D texture3, Sampler2D texture4, Sampler2D texture5, Sampler2D texture6, Sampler2D texture7, Sampler2D texture8, Sampler2D texture9, Sampler2D texture10)
{
    if (textureIndex == 0)
    {
        return texture1.Sample(uv);
    }
    else
    {
        if (textureIndex == 1)
        {
            return texture2.Sample(uv);
        }
        else
        {
            if (textureIndex == 2)
            {
                return texture3.Sample(uv);
            }
            else
            {
                if (textureIndex == 3)
                {
                    return texture4.Sample(uv);
                }
                else
                {
                    if (textureIndex == 4)
                    {
                        return texture5.Sample(uv);
                    }
                    else
                    {
                        if (textureIndex == 5)
                        {
                            return texture6.Sample(uv);
                        }
                        else
                        {
                            if (textureIndex == 6)
                            {
                                return texture7.Sample(uv);
                            }
                            else
                            {
                                if (textureIndex == 7)
                                {
                                    return texture8.Sample(uv);
                                }
                                else
                                {
                                    if (textureIndex == 8)
                                    {
                                        return texture9.Sample(uv);
                                    }
                                    else
                                    {
                                        if (textureIndex == 9)
                                        {
                                            return texture10.Sample(uv);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    return float4(0.0);
}

float2 parallaxMapping(float2  texCoords, float3  viewDir, UBO  uniforms, Sampler2D texture1, Sampler2D texture2, Sampler2D texture3, Sampler2D texture4, Sampler2D texture5, Sampler2D texture6, Sampler2D texture7, Sampler2D texture8, Sampler2D texture9, Sampler2D texture10)
{
    float3 v = normalize(viewDir);
    float numLayers = lerp(32.0, 8.0, abs(dot(float3(0.0, 0.0, 1.0), v)));
    float layerDepth = 1.0 / numLayers;
    float currentLayerDepth = 0.0;
    float2 P = (v.xy / float2(max(v.z, 0.0500000007))) * 0.0399999991;
    float2 deltaTexCoords = P / float2(numLayers);
    float2 currentTexCoords = texCoords;
    int textureIndex = -1;
    for (int i = 0; i < uniforms.textureCount; i++)
    {
        if (uniforms.textureTypes[i].x == 6)
        {
            textureIndex = i;
            break;
        }
    }
    if (textureIndex == (-1))
    {
        return currentTexCoords;
    }
    int param = textureIndex;
    float2 param_1 = currentTexCoords;
    float currentDepthMapValue = 1.0 - sampleTextureAt(param, param_1, texture1, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10).x;
    int maxIterations = int(numLayers) + 1;
    int iteration = 0;
    while (currentLayerDepth < currentDepthMapValue && iteration < maxIterations)
    {
        currentTexCoords -= deltaTexCoords;
        int param_2 = textureIndex;
        float2 param_3 = currentTexCoords;
        currentDepthMapValue = 1.0 - sampleTextureAt(param_2, param_3, texture1, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10).x;
        currentLayerDepth += layerDepth;
        iteration++;
    }
    float2 prevTexCoords = currentTexCoords + deltaTexCoords;
    float afterDepth = currentDepthMapValue - currentLayerDepth;
    int param_4 = textureIndex;
    float2 param_5 = prevTexCoords;
    float beforeDepth = 1.0 - sampleTextureAt(param_4, param_5, texture1, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10).x - (currentLayerDepth - layerDepth);
    float denom = afterDepth - beforeDepth;
    float weight = abs(denom) > 9.99999975e-05 ? clamp(afterDepth / denom, 0.0, 1.0) : 0.0;
    currentTexCoords = (prevTexCoords * weight) + (currentTexCoords * (1.0 - weight));
    return currentTexCoords;
}

float4 enableTextures(int  type, UBO  uniforms, Sampler2D texture1, float2 texCoord, Sampler2D texture2, Sampler2D texture3, Sampler2D texture4, Sampler2D texture5, Sampler2D texture6, Sampler2D texture7, Sampler2D texture8, Sampler2D texture9, Sampler2D texture10)
{
    float4 color = float4(0.0);
    int count = 0;
    for (int i = 0; i < uniforms.textureCount; i++)
    {
        if (uniforms.textureTypes[i].x == type)
        {
            if (i == 0)
            {
                color += texture1.Sample(texCoord);
            }
            else
            {
                if (i == 1)
                {
                    color += texture2.Sample(texCoord);
                }
                else
                {
                    if (i == 2)
                    {
                        color += texture3.Sample(texCoord);
                    }
                    else
                    {
                        if (i == 3)
                        {
                            color += texture4.Sample(texCoord);
                        }
                        else
                        {
                            if (i == 4)
                            {
                                color += texture5.Sample(texCoord);
                            }
                            else
                            {
                                if (i == 5)
                                {
                                    color += texture6.Sample(texCoord);
                                }
                                else
                                {
                                    if (i == 6)
                                    {
                                        color += texture7.Sample(texCoord);
                                    }
                                    else
                                    {
                                        if (i == 7)
                                        {
                                            color += texture8.Sample(texCoord);
                                        }
                                        else
                                        {
                                            if (i == 8)
                                            {
                                                color += texture9.Sample(texCoord);
                                            }
                                            else
                                            {
                                                if (i == 9)
                                                {
                                                    color += texture10.Sample(texCoord);
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            count++;
        }
    }
    if (count > 0)
    {
        color /= float4(float(count));
    }
    if (count == 0)
    {
        return float4(-1.0);
    }
    return color;
}

[[vk::binding(0, 1)]] ConstantBuffer<UBO> uniforms;
[[vk::push_constant]] ConstantBuffer<MaterialPush> material;
[[vk::binding(0, 2)]] Sampler2D texture1;
[[vk::binding(1, 2)]] Sampler2D texture2;
[[vk::binding(2, 2)]] Sampler2D texture3;
[[vk::binding(3, 2)]] Sampler2D texture4;
[[vk::binding(4, 2)]] Sampler2D texture5;
[[vk::binding(5, 2)]] Sampler2D texture6;
[[vk::binding(6, 2)]] Sampler2D texture7;
[[vk::binding(7, 2)]] Sampler2D texture8;
[[vk::binding(8, 2)]] Sampler2D texture9;
[[vk::binding(9, 2)]] Sampler2D texture10;
[shader("fragment")]
FragmentOutput fragmentMain(FragmentInput input, float4 gl_FragCoord : SV_Position)
{
    FragmentOutput output = {};
    if (input.dissolve > 0.0)
    {
        float2 cell = floor(gl_FragCoord.xy);
        float noise = frac(52.9829189 * frac(dot(cell, float2(0.06711056, 0.00583715))));
        if (input.dissolve <= 1.0 ? noise < input.dissolve : noise >= input.dissolve - 1.0)
            discard;
    }
    int idx0 = -1;
    int idx5 = -1;
    int idx6 = -1;
    int idx9 = -1;
    int idx10 = -1;
    int idx11 = -1;
    int idx12 = -1;
    int idx14 = -1;
    uint typeMask = 0u;
    bool hasDuplicate = false;
    for (int i = 0; i < uniforms.textureCount; i++)
    {
        int t = uniforms.textureTypes[i].x;
        if (t >= 0 && t < 31)
        {
            uint bit = 1u << uint(t);
            if ((typeMask & bit) != 0u)
                hasDuplicate = true;
            typeMask |= bit;
        }
        if (t == 0 && idx0 == -1) idx0 = i;
        else if (t == 5 && idx5 == -1) idx5 = i;
        else if (t == 6 && idx6 == -1) idx6 = i;
        else if (t == 9 && idx9 == -1) idx9 = i;
        else if (t == 10 && idx10 == -1) idx10 = i;
        else if (t == 11 && idx11 == -1) idx11 = i;
        else if (t == 12 && idx12 == -1) idx12 = i;
        else if (t == 14 && idx14 == -1) idx14 = i;
    }
    float2 texCoord = input.TexCoord * uniforms.textureScale + uniforms.textureOffset;
    bool hasParallaxMap = (typeMask & (1u << 6u)) != 0u;
    row_major float3x3 TBN = {};
    if (hasParallaxMap)
    {
        TBN[0] = input.TBN_0;
        TBN[1] = input.TBN_1;
        TBN[2] = input.TBN_2;
        float3 tangentViewDir = normalize(mul((uniforms.cameraPosition - input.FragPos), transpose(TBN)));
        float2 param = texCoord;
        float3 param_1 = tangentViewDir;
        texCoord = parallaxMapping(param, param_1, uniforms, texture1, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10);
    }
    float4 sampledColor = float4(-1.0);
    if ((typeMask & (1u << 0u)) != 0u)
    {
        sampledColor = hasDuplicate
            ? enableTextures(0, uniforms, texture1, texCoord, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10)
            : sampleTextureAt(idx0, texCoord, texture1, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10);
    }
    bool hasColorTexture = any(sampledColor != float4(-1.0));
    float4 baseColor = float4(material.albedo[0], material.albedo[1], material.albedo[2], 1.0);
    if (hasColorTexture)
        baseColor *= sampledColor;
    if (uniforms.alphaCutoff >= 0.0)
    {
        float2 texel = texCoord * 2048.0;
        float2 du = ddx(texel);
        float2 dv = ddy(texel);
        float mip = max(0.0, 0.5 * log2(max(max(dot(du, du), dot(dv, dv)), 1e-8)));
        float coverage = baseColor.a * uniforms.albedoAlpha * (1.0 + mip * 0.3);
        if (coverage < uniforms.alphaCutoff)
            discard;
    }
    else if ((typeMask & (1u << 12u)) != 0u)
    {
        float4 opacityTex = hasDuplicate
            ? enableTextures(12, uniforms, texture1, texCoord, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10)
            : sampleTextureAt(idx12, texCoord, texture1, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10);
        if (any(opacityTex != float4(-1.0)) && opacityTex.r < 0.1)
            discard;
    }
    float normalStrength = max(uniforms.normalMapStrength, 0.0f);
    bool useNormalMap = (uniforms.useNormalMap != 0u) && (normalStrength > 0.0f) && ((typeMask & (1u << 5u)) != 0u);
    float3 normal = normalize(input.Normal);
    if (useNormalMap)
    {
        float2 normUV = texCoord + input.textureUvOffsets.xy * uniforms.textureScale;
        float4 normTexture = hasDuplicate
            ? enableTextures(5, uniforms, texture1, normUV, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10)
            : sampleTextureAt(idx5, normUV, texture1, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10);
        if (normTexture.x != (-1.0) && normTexture.y != (-1.0) && normTexture.z != (-1.0))
        {
            if (!hasParallaxMap)
            {
                TBN[0] = input.TBN_0;
                TBN[1] = input.TBN_1;
                TBN[2] = input.TBN_2;
            }
            float3 tangentNormal = (normTexture.xyz * 2.0) - float3(1.0);
            if (uniforms.detailNormal.z > 0.0)
            {
                float2 detailUV = input.TexCoord * uniforms.textureScale * uniforms.detailNormal.z;
                detailUV = float2(-detailUV.y, detailUV.x) + uniforms.detailNormal.xy;
                float2 detail = (hasDuplicate
                    ? enableTextures(5, uniforms, texture1, detailUV, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10)
                    : sampleTextureAt(idx5, detailUV, texture1, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10)).xy * 2.0 - 1.0;
                tangentNormal.xy += float2(detail.y, -detail.x) * 0.48;
            }
            tangentNormal.xy *= normalStrength;
            tangentNormal = normalize(tangentNormal);
            normal = normalize(mul(tangentNormal, TBN));
        }
    }
    float3 albedoColor = baseColor.xyz;
    float4 pbrPackTex = float4(-1.0);
    if ((typeMask & (1u << 14u)) != 0u)
    {
        float2 pbrUV = texCoord + input.textureUvOffsets.zw * uniforms.textureScale;
        pbrPackTex = hasDuplicate
            ? enableTextures(14, uniforms, texture1, pbrUV, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10)
            : sampleTextureAt(idx14, pbrUV, texture1, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10);
    }
    bool hasPbrPack = any(pbrPackTex != float4(-1.0));
    float metallicValue = material.metallic;
    if (hasPbrPack)
    {
        metallicValue *= pbrPackTex.z;
    }
    else if ((typeMask & (1u << 9u)) != 0u)
    {
        float4 metallicTex = hasDuplicate
            ? enableTextures(9, uniforms, texture1, texCoord, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10)
            : sampleTextureAt(idx9, texCoord, texture1, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10);
        if (any(metallicTex != float4(-1.0)))
            metallicValue *= metallicTex.x;
    }
    float roughnessValue = material.roughness;
    if (hasPbrPack)
    {
        roughnessValue *= pbrPackTex.y;
    }
    else if ((typeMask & (1u << 10u)) != 0u)
    {
        float4 roughnessTex = hasDuplicate
            ? enableTextures(10, uniforms, texture1, texCoord, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10)
            : sampleTextureAt(idx10, texCoord, texture1, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10);
        if (any(roughnessTex != float4(-1.0)))
            roughnessValue *= roughnessTex.x;
    }
    float aoValue = material.ao;
    float4 aoTex = float4(-1.0);
    if ((typeMask & (1u << 11u)) != 0u)
    {
        float2 aoUV = texCoord + input.aoUvOffset * uniforms.textureScale;
        aoTex = hasDuplicate
            ? enableTextures(11, uniforms, texture1, aoUV, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10)
            : sampleTextureAt(idx11, aoUV, texture1, texture2, texture3, texture4, texture5, texture6, texture7, texture8, texture9, texture10);
    }
    if (any(aoTex != float4(-1.0)))
    {
        aoValue *= aoTex.x;
    }
    else if (hasPbrPack)
    {
        aoValue *= pbrPackTex.x;
    }
    metallicValue = clamp(metallicValue, 0.0, 1.0);
    roughnessValue = clamp(roughnessValue, 0.0, 1.0);
    aoValue = clamp(aoValue, 0.0, 1.0);
    float nonlinearDepth = gl_FragCoord.z;
    output.gPosition = float4(input.FragPos, nonlinearDepth);
    float3 n = normalize(normal);
    bool _639 = !all(n == n);
    bool _646;
    if (!_639)
    {
        _646 = length(n) < 9.99999975e-05;
    }
    else
    {
        _646 = _639;
    }
    if (_646)
    {
        n = normalize(input.Normal);
    }
    bool maskedLeaf = uniforms.alphaCutoff >= 0.0 && input.vegetationTint.w > 0.5;
    bool leaf = (uniforms.alphaCutoff >= 0.0 || uniforms.useTexture == 0u) && input.vegetationTint.w > 0.5;
    if (maskedLeaf)
        aoValue *= saturate(input.outColor.r);
    else if (leaf)
        aoValue *= clamp(input.vegetationTint.w - 1.0, 0.0, 1.0);
    if (leaf)
        roughnessValue = clamp(roughnessValue, 0.28, 0.88);
    output.gNormal = float4(n, leaf ? 0.5 : 1.0);
    float3 tint = input.vegetationTint.xyz;
    if (maskedLeaf)
        tint *= input.outColor.g * lerp(float3(1.2, 1.06, .58), float3(1.0), saturate(input.outColor.b));
    float3 a = clamp(albedoColor * tint, float3(0.0), float3(1.0));
    if (!all(a == a))
    {
        a = float3(0.0);
    }
    output.gAlbedoSpec = float4(a, aoValue);
    output.gMaterial = float4(metallicValue, roughnessValue, aoValue, clamp(material.reflectivity, 0.0, 1.0));
    output.gOptical = float4(clamp(material.transmittance, 0.0, 1.0),
                             max(material.ior, 1.0001),
                             max(material.abbeNumber, 0.0),
                             max(material.attenuationDistance, 0.0001));
    float absorptionStrength = max(material.volumeAbsorptionStrength, 0.0);
    float scatteringStrength = max(material.volumeScatteringStrength, 0.0);
    float extinctionStrength = absorptionStrength + scatteringStrength;
    float3 mediumColor = clamp(material.attenuationColor, float3(0.0),
                               float3(1.0));
    float mediumExtinction = 0.0;
    if (material.isVolume > 0.5 && material.volumeDensity > 0.0)
    {
        mediumColor = extinctionStrength > 0.0001
                          ? clamp((material.volumeAbsorptionColor *
                                       absorptionStrength +
                                   material.volumeScatteringColor *
                                       scatteringStrength) /
                                      extinctionStrength,
                                  float3(0.0), float3(1.0))
                          : float3(1.0);
        mediumExtinction = material.volumeDensity * extinctionStrength;
    }
    output.gMedium = float4(mediumColor, mediumExtinction);
    output.gEmission = float4(max(material.emissiveColor, 0.0) * max(material.emissiveIntensity, 0.0), 1.0);
    return output;
}
#endif
