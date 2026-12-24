// ─────────────────────────────────────────────────────────────
// CloudBillboard.hlsl — M2 视差云团（相机朝向 quad，每朵 2 三角形）
// 形状与体积感全部由噪声在片元里生成，不用贴图：
//   · 横向椭圆 + fbm 扰动轮廓，边缘略硬（卡通感）
//   · 两色分层：底淡蓝紫 / 顶亮白（噪声错开明暗交界）
//   · 太阳侧一点暖色亮边，远处融进地平线色
// 注意：与 Sky.hlsl 的云穹是两层——云穹负责天际线远景，本 Pass 负责有视差的近景云团。
// ─────────────────────────────────────────────────────────────
#include "common/SharedTypes.h"
#include "common/Noise.hlsl"

struct VSInput {
    float3 position : POSITION;
    float seed : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float opacity : TEXCOORD2;
    float fog : TEXCOORD3;
};

struct PSInput {
    float4 position : SV_Position;
    float seed : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float opacity : TEXCOORD2;
    float fog : TEXCOORD3;
};

PSInput VSMain(VSInput input) {
    PSInput o;
    o.position = mul(float4(input.position, 1.0f), gFrame.viewProj);
    o.seed = input.seed;
    o.uv = input.uv;
    o.opacity = input.opacity;
    o.fog = input.fog;
    return o;
}

float4 PSMain(PSInput input) : SV_Target {
    // 中心化：uv.v=0 在顶部 → q.y 向上为正
    float2 q = float2(input.uv.x * 2.0f - 1.0f, 1.0f - input.uv.y * 2.0f);
    const float time = gFrame.cameraPosition.w;
    const float2 flow = float2(input.seed * 13.7f, input.seed * 7.1f) + float2(time * 0.010f, 0.0f);

    // 轮廓：横向椭圆 + 两层噪声扰动（基础半径比 quad 小一圈，边缘留出余量）
    const float2 nq = q * float2(1.0f, 1.28f);
    const float r = length(nq);
    const float n = Fbm2(q * 1.55f + flow, 4);
    const float n2 = Fbm2(q * 3.20f + flow * 1.7f + float2(3.1f, 9.2f), 2);
    const float shape = 0.90f - r + (n - 0.5f) * 0.62f + (n2 - 0.5f) * 0.16f;
    float alpha = smoothstep(0.00f, 0.10f, shape);
    // 边界保护：靠近 quad 四边强制淡出到 0，避免云块被矩形裁出直边
    const float border = 1.0f - smoothstep(0.80f, 0.97f, max(abs(q.x), abs(q.y)));
    alpha *= border;
    if (alpha < 0.004f) discard;

    // 两色分层：底淡蓝紫、顶亮白；噪声错开交界，交界也用窄 smoothstep 保持硬边
    const float hl = q.y * 0.52f + 0.5f + (n2 - 0.5f) * 0.42f + (n - 0.5f) * 0.18f;
    const float lit = smoothstep(0.45f, 0.51f, hl);
    const float3 cBot = float3(0.68f, 0.78f, 0.95f);
    const float3 cTop = float3(1.0f, 0.995f, 0.985f);
    float3 col = lerp(cBot, cTop, lit);

    // 太阳侧暖色亮边
    const float warm = smoothstep(0.70f, 0.90f, hl) * saturate(n2);
    col += gFrame.sunColor.rgb * warm * 0.10f;

    // 距离雾：融进地平线，避免远处云团过"实"
    col = lerp(col, gFrame.skyHorizon.rgb, saturate(input.fog));

    return float4(saturate(col), saturate(alpha * input.opacity));
}
