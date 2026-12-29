// ─────────────────────────────────────────────────────────────
// Debris.hlsl — 击碎岩石的碎石粒子（P1 V-08 收尾）
//   · 碎石块：CPU 每帧展开成世界空间三角形（低模棱锥块，平面法线 + 顶点色），
//            走与道具/地形同一套 StylizedShade（Ramp 行 0 Cel 色阶）+ CSM 阴影 + 距离雾
//   · 尘土：相机朝向的软圆 billboard（alpha 混合、不写深度），
//            颜色取 Ramp 行 4（岩石渐变）的浅色端，风格化而非写实烟雾
//   · 无贴图、无第三方依赖；粒子播完 CPU 侧池清空，缓冲区每帧重建，不留残留实例
// ─────────────────────────────────────────────────────────────
#include "common/SharedTypes.h"
#include "common/StylizedLighting.hlsl"

Texture2D<float4> gRamp : register(t1);
SamplerState gRampSampler : register(s0);
SamplerState gPointClamp : register(s3);

// ── 碎石块 ──────────────────────────────────────────────────
struct ChunkVSIn {
    float3 position : POSITION;
    float3 normal : NORMAL;
    float4 color : COLOR0;
};

struct ChunkPSIn {
    float4 position : SV_Position;
    float3 worldPos : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float4 color : TEXCOORD2;
};

ChunkPSIn VSChunk(ChunkVSIn input) {
    ChunkPSIn o;
    o.position = mul(float4(input.position, 1.0f), gFrame.viewProj);
    o.worldPos = input.position;
    o.normal = input.normal;
    o.color = input.color;
    return o;
}

float4 PSChunk(ChunkPSIn input) : SV_Target {
    float3 N = normalize(input.normal);
    const float3 V = normalize(gFrame.cameraPosition.xyz - input.worldPos);
    // 棱锥块体积很小，双面薄壳更容易读成"石块"而不是"纸片"
    if (dot(N, V) < 0.0f) N = -N;

    const float shadow = SampleShadow(input.worldPos, N, input.position.xy);
    // 粗糙度拉满：小块上出现高光点会闪成噪点，风格化碎片只要明暗两阶
    float3 color = StylizedShade(input.color.rgb, N, V, input.worldPos, shadow, 0.95f, 0.12f, gRamp,
                                 gRampSampler);
    color = ApplyFog(color, input.worldPos);
    return float4(color, 1.0f);
}

// ── 尘土团（相机朝向 billboard，alpha 混合） ─────────────────
struct DustVSIn {
    float3 position : POSITION;
    float2 uv : TEXCOORD0;
    float2 extra : TEXCOORD1;   // x = alpha（含淡出）, y = 形状/色调种子 0..1
};

struct DustPSIn {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float2 extra : TEXCOORD1;
    float3 worldPos : TEXCOORD2;
};

DustPSIn VSDust(DustVSIn input) {
    DustPSIn o;
    o.position = mul(float4(input.position, 1.0f), gFrame.viewProj);
    o.uv = input.uv;
    o.extra = input.extra;
    o.worldPos = input.position;
    return o;
}

float4 PSDust(DustPSIn input) : SV_Target {
    // 两瓣圆叠成蓬松轮廓（比例压扁一点，更像贴地扬起的土）
    const float2 q = float2(input.uv.x * 2.0f - 1.0f, (input.uv.y * 2.0f - 1.0f) * 1.12f);
    const float seed = input.extra.y;
    const float2 c1 = float2(cos(seed * 6.2831853f), sin(seed * 6.2831853f)) * 0.18f;
    const float a1 = saturate(1.0f - length(q - c1) * 1.15f);
    const float a2 = saturate(1.0f - length(q + c1 * 0.85f) * 1.55f);
    float a = saturate(a1 * 1.05f + a2 * 0.85f);
    a = a * a * (3.0f - 2.0f * a);   // 平滑边（卡通粉尘不画硬边）

    const float alpha = a * input.extra.x;
    if (alpha < 0.004f) discard;

    // 颜色走既有 Ramp 行 4（岩石渐变）的浅色端，再混一点地平线色避免脏灰
    const float3 dustTone = SampleRamp(gRamp, gRampSampler, 0.78f, 4.0f);
    float3 color = lerp(dustTone, gFrame.skyHorizon.rgb, 0.28f) * lerp(0.92f, 1.10f, frac(seed * 3.7f));
    color = ApplyFog(color, input.worldPos);
    return float4(color, alpha);
}
