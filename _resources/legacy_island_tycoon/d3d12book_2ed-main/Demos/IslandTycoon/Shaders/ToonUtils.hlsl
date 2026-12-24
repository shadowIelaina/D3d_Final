// A：赛璐璐（Cel）通用函数——硬阴影 / 三档明暗 / 阶梯雾。
// 由 Toon.hlsl 与 TerrainToon.hlsl 共用；调用前需已 include "Shaders/Common.hlsl"。
#ifndef ISLAND_TOON_UTILS
#define ISLAND_TOON_UTILS

// 单 tap 硬阴影（卡通风格不要 PCF 软边；PCF 9 tap 的软边会破坏色块感）
float ToonHardShadowFactor(float4 shadowPosH)
{
    Texture2D shadowMap = ResourceDescriptorHeap[gSunShadowMapIndex];
    shadowPosH.xyz /= shadowPosH.w;
    return shadowMap.SampleCmpLevelZero(GetShadowSampler(), shadowPosH.xy, shadowPosH.z).r;
}

// 三档硬边光照权重：暗 / 中 / 亮，hard 为过渡宽度（越小边缘越硬）
float ToonLightBand(float ndl, float hard)
{
    float band = 0.0f;
    band += 0.35f * smoothstep(-hard, hard, ndl);
    band += 0.40f * smoothstep(0.45f - hard, 0.45f + hard, ndl);
    band += 0.25f * smoothstep(0.80f - hard, 0.80f + hard, ndl);
    return band;
}

// 阶梯雾：距离归一化后量化成 3 级，形成手绘式分层远景
float3 ToonStepFog(float3 color, float3 posW)
{
    float dist = length(gEyePosW - posW);
    float fog = saturate((dist - gFogStart) / max(gFogRange, 1.0f));
    fog = floor(fog * 3.0f + 0.5f) / 3.0f;
    return lerp(color, gFogColor.rgb, fog * 0.85f * (float)gFogEnabled);
}

#endif
