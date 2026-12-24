// ─────────────────────────────────────────────────────────────
// Common.hlsl — 全工程共用的常量、工具函数
// M0 只被 Hud.hlsl 之外的基础 Pass 使用；后续里程碑会继续扩展。
// ─────────────────────────────────────────────────────────────
#ifndef SI_COMMON_HLSL
#define SI_COMMON_HLSL

// ── 数学小工具 ──────────────────────────────────────────────
static const float SI_PI = 3.14159265359f;

float Luminance(float3 c) {
    return dot(c, float3(0.2126f, 0.7152f, 0.0722f));
}

// 视线方向 → 世界方向（用于天空/云等需要重建射线的 Pass）
float3 ScreenToWorldRay(float2 ndc, float4x4 invViewProj) {
    float4 nearP = mul(float4(ndc, 0.0f, 1.0f), invViewProj);
    float4 farP = mul(float4(ndc, 1.0f, 1.0f), invViewProj);
    float3 n = nearP.xyz / nearP.w;
    float3 f = farP.xyz / farP.w;
    return normalize(f - n);
}

// 饱和度控制（风格化调色的基础操作）
float3 Saturate3(float3 c, float amount) {
    float l = Luminance(c);
    return lerp(float3(l, l, l), c, amount);
}

#endif  // SI_COMMON_HLSL
