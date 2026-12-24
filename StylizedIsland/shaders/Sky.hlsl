// ─────────────────────────────────────────────────────────────
// Sky.hlsl — 解析天空：地平线 → 天顶渐变 + 太阳盘/光晕
// 全屏三角形（无顶点缓冲），输出直接写入后台缓冲（M1 尚无云，M2 加入卡通云）
// ─────────────────────────────────────────────────────────────
#include "common/SharedTypes.h"
#include "common/Common.hlsl"
#include "common/Noise.hlsl"

struct VSOutput {
    float4 position : SV_Position;
    float2 ndc : TEXCOORD0;
};

VSOutput VSMain(uint vertexId : SV_VertexID) {
    // (0,0) (2,0) (0,2) → 覆盖整屏的单个三角形
    float2 p = float2(float((vertexId << 1) & 2), float(vertexId & 2));
    float2 ndc = p * 2.0f - 1.0f;

    VSOutput o;
    o.position = float4(ndc, 0.0f, 1.0f);
    o.ndc = ndc;
    return o;
}

float4 PSMain(VSOutput input) : SV_Target {
    float3 dir = normalize(ScreenToWorldRay(input.ndc, gFrame.invViewProj));

    // 天空主渐变：地平线偏暖白，天顶青蓝；指数让低空更通透
    float h = saturate(dir.y);
    float3 sky = lerp(gFrame.skyHorizon.rgb, gFrame.skyTop.rgb, pow(h, 0.62f));

    // 地平线附近额外一层淡雾辉光（俯视时形成远处的空气感）
    float horizonGlow = pow(1.0f - h, 8.0f);
    sky += gFrame.skyHorizon.rgb * horizonGlow * 0.18f;

    // 太阳：干净的圆盘 + 两层柔光晕
    float sd = saturate(dot(dir, gFrame.sunDirection.xyz));
    sky += gFrame.sunColor.rgb * pow(sd, 1400.0f) * 3.2f;
    sky += gFrame.sunColor.rgb * pow(sd, 48.0f) * 0.30f;
    sky += gFrame.sunColor.rgb * pow(sd, 6.0f) * 0.07f;

    // 地平线以下（没有地形时露出的部分）：压暗一点，避免噪点感
    float below = saturate(-dir.y * 5.0f);
    sky = lerp(sky, gFrame.skyHorizon.rgb * 0.88f, below);

    // 输出前抖动，消除 8bit 渐变色带（不是风格化颗粒）
    sky += DitherNoise(input.position.xy);
    return float4(saturate(sky), 1.0f);
}
