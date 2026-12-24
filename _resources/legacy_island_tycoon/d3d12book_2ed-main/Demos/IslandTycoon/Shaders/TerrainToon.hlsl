// A：地形赛璐璐像素着色阶段。复用 Shaders/Terrain.hlsl 的 VS/HS/DS 与
// 材质混合函数（CalcBlendedMaterialData / EstimateTangentFrame），只替换 PS：
// 硬边色带 + 单 tap 硬阴影 + 阶梯雾，不做外壳描边（地形描边会露缝）。
// 编译入口：[-E ToonPS -T ps_6_6]

#include "Shaders/Terrain.hlsl"
#include "Demos/IslandTycoon/Shaders/ToonUtils.hlsl"

float4 ToonPS(DomainOut pin) : SV_Target
{
    float4 diffuseAlbedo;
    float3 normalMapSample;
    float3 fresnelR0;
    float3 glossHeightAo;
    CalcBlendedMaterialData(pin.TexC, diffuseAlbedo, normalMapSample, fresnelR0, glossHeightAo);

    float3 tangentW;
    float3 bitangentW;
    float3 normalW;
    EstimateTangentFrame(pin.TexC, tangentW, bitangentW, normalW);
    normalW = normalize(normalW);

    float3 L = -normalize(gLights[0].Direction);
    float band = ToonLightBand(dot(normalW, L), 0.035f);

    float shadow = 1.0f;
    if (gShadowsEnabled)
        shadow = ToonHardShadowFactor(pin.ShadowPosH);
    band *= lerp(0.60f, 1.0f, shadow);

    float3 shadowTint = float3(0.55f, 0.63f, 0.80f);
    float3 litTint    = float3(1.05f, 1.01f, 0.95f);
    float3 color = diffuseAlbedo.rgb * lerp(shadowTint, litTint, saturate(band));

    color = ToonStepFog(color, pin.PosW);
    return float4(color, diffuseAlbedo.a);
}
