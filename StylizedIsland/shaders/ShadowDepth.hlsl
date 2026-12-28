// ─────────────────────────────────────────────────────────────
// ShadowDepth.hlsl — CSM 阴影深度 Pass（只写深度，无像素着色器输出）
// 每个级联通过根常量传入一个 lightViewProj
//   · VSMain             地形（单网格）
//   · VSMainInstanced    M3 植被（树/灌木/岩石实例，只做 Y 轴旋转 + 缩放，不摆风）
//   · VSMainPropAnimated M4 道具 + P1.5 主角（同一套实例变换，主角额外查逐帧动画表；
//                        根签名另带 b1 heroAnim0/1 与 t3 动画缓冲，植被不用这两个绑定）
// ─────────────────────────────────────────────────────────────
cbuffer CascadeConstants : register(b0) {
    row_major float4x4 gLightViewProj;
};

struct VSInput {
    float3 position : POSITION;
};

float4 VSMain(VSInput input) : SV_Position {
    return mul(float4(input.position, 1.0f), gLightViewProj);
}

struct VSInstancedInput {
    float3 position : POSITION;
    float3 instPos : INSTPOS;
    float instYaw : INSTYAW;
    float instScale : INSTSCALE;
};

float4 VSMainInstanced(VSInstancedInput input) : SV_Position {
    const float cy = cos(input.instYaw);
    const float sy = sin(input.instYaw);
    const float3 lp = input.position * input.instScale;
    const float3 wp = float3(lp.x * cy + lp.z * sy, lp.y, -lp.x * sy + lp.z * cy) + input.instPos;
    return mul(float4(wp, 1.0f), gLightViewProj);
}

// ── 主角：与 VSMainInstanced 同一变换，位置改从 gHeroAnim 逐帧表取（vid 为烘焙顶点序） ──
cbuffer HeroAnimConstants : register(b1) {
    float4 gHeroAnim0;
    float4 gHeroAnim1;
};

#include "common/HeroAnim.hlsl"

struct VSHeroInput {
    float3 position : POSITION;   // 读不到（实际位置来自动画表），占位保持布局一致
    float3 instPos : INSTPOS;
    float instYaw : INSTYAW;
    float instScale : INSTSCALE;
    uint vid : SV_VertexID;
};

float4 VSMainHero(VSHeroInput input) : SV_Position {
    const float3 restPos = SampleHeroPose(input.vid, gHeroAnim0, gHeroAnim1).pos;
    const float cy = cos(input.instYaw);
    const float sy = sin(input.instYaw);
    const float3 lp = restPos * input.instScale;
    const float3 wp = float3(lp.x * cy + lp.z * sy, lp.y, -lp.x * sy + lp.z * cy) + input.instPos;
    return mul(float4(wp, 1.0f), gLightViewProj);
}
