// ─────────────────────────────────────────────────────────────
// Vegetation.hlsl — M3 植被（树 / 灌木 / 草簇 / 岩石，全部实例化绘制）
//   · 顶点：单株低模网格（槽 0）+ 每实例数据（槽 1，PER_INSTANCE_DATA）
//   · 风场：弯曲权重 ∝ 归一化高度²，沿风向双频摆动 + 大尺度阵风 + 侧向叶片抖动
//   · 片元：Ramp LUT 渐变（行 2 草 / 4 岩石 / 6 树冠 / 7 树皮）× 顶点色，走统一 Cel 光照
//   · 草：不按正反面翻转法线（法线向上偏置），并加视线朝太阳时的透光补色
// ─────────────────────────────────────────────────────────────
#include "common/SharedTypes.h"
#include "common/Noise.hlsl"
#include "common/StylizedLighting.hlsl"

Texture2D<float4> gRamp : register(t1);
SamplerState gPointClamp : register(s3);

struct VSInput {
    // 槽 0：单株网格
    float3 position : POSITION;
    float3 normal : NORMAL;
    float4 color : COLOR0;
    float2 uv : TEXCOORD0;
    // 槽 1：实例（偏移见 VegetationPass.cpp 的输入布局）
    float3 instPos : INSTPOS;
    float instYaw : INSTYAW;
    float instScale : INSTSCALE;
    float instSway : INSTSWAY;
    float instTint : INSTTINT;
    float instKind : INSTKIND;
    float4 instWind : INSTWIND;
};

struct PSInput {
    float4 position : SV_Position;
    float3 worldPos : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float4 color : TEXCOORD3;
    nointerpolation float tint : TEXCOORD4;
    nointerpolation float kind : TEXCOORD5;
};

PSInput VSMain(VSInput input) {
    // 绕 Y 轴旋转 + 缩放 + 平移
    const float cy = cos(input.instYaw);
    const float sy = sin(input.instYaw);
    const float3 lp = input.position * input.instScale;
    float3 wp = float3(lp.x * cy + lp.z * sy, lp.y, -lp.x * sy + lp.z * cy) + input.instPos;
    const float3 n = float3(input.normal.x * cy + input.normal.z * sy, input.normal.y,
                            -input.normal.x * sy + input.normal.z * cy);

    // ── 风场（windParams: x 强度, y 频率, z 时间秒） ──
    const float t = gFrame.windParams.z;
    const float strength = gFrame.windParams.x;
    const float freq = gFrame.windParams.y;
    const float hf = saturate(input.uv.x);  // 0 根部 → 1 梢部
    const float bend = hf * hf;
    const float amp = input.instWind.x * input.instScale;  // 梢部最大摆幅（米）
    if (amp > 1e-4f && bend > 1e-4f) {
        const float2 wdir = float2(0.86f, 0.50f);   // 风向（XZ 平面）
        const float2 wperp = float2(-0.50f, 0.86f);
        const float2 p = wp.xz;                     // 用世界坐标保证相邻植株相位连续（成片倒伏）
        const float phase = input.instSway;
        const float wave = sin(t * 2.2f * freq + phase + dot(p, wdir) * 0.30f) * 0.65f +
                           sin(t * 3.7f * freq + phase * 1.7f + dot(p, wperp) * 0.45f) * 0.35f;
        const float gust = 0.60f + 0.40f * sin(t * 0.55f * freq + dot(p, wdir) * 0.045f);
        const float flutter = sin(t * 5.3f * freq + phase * 2.3f + dot(p, wperp) * 1.10f) * 0.22f;
        const float gain = amp * bend * (strength / 0.6f);
        wp.xz += wdir * (wave * gust * gain) + wperp * (flutter * gain);
    }

    PSInput o;
    o.position = mul(float4(wp, 1.0f), gFrame.viewProj);
    o.worldPos = wp;
    o.normal = n;
    o.uv = input.uv;
    o.color = input.color;
    o.tint = input.instTint;
    o.kind = input.instKind;
    return o;
}

float4 PSMain(PSInput input, bool frontFace : SV_IsFrontFace) : SV_Target {
    const bool isGrass = input.kind > 1.5f && input.kind < 2.5f;
    const bool isCanopy = input.kind < 1.5f;
    const bool isRock = input.kind > 2.5f;

    // 草法线向上偏置（双面一致）；其余背面翻转法线
    float3 N = normalize(input.normal);
    if (!frontFace && !isGrass) N = -N;
    const float3 V = normalize(gFrame.cameraPosition.xyz - input.worldPos);

    // ── Ramp 渐变 × 顶点色 ──
    const float row = input.color.a;
    const float3 rampCol = SampleRamp(gRamp, gPointClamp, saturate(input.uv.y), row);
    float3 albedo = rampCol * input.color.rgb;

    // 实例色相抖动：偏青 ↔ 偏黄（草的色相变化收一半，避免整片草地变成黄点）
    const float tintT = saturate(input.tint) * (isGrass ? 0.5f : 1.0f);
    albedo *= lerp(float3(0.94f, 1.00f, 0.96f), float3(1.06f, 1.02f, 0.88f), tintT);
    // 草：整体压一点亮度，让草簇读作草地纹理而不是一粒粒亮点
    if (isGrass) albedo *= 0.90f;

    // 树冠：低频斑块打破平涂（频率低，远处不闪）
    if (isCanopy) {
        const float patch = Fbm2(input.worldPos.xz * 0.38f + input.worldPos.y * 0.23f, 2);
        albedo *= 0.92f + 0.16f * patch;
    }
    // 岩石：朝上的面略亮，棱面层次更清楚
    if (isRock) {
        albedo *= lerp(0.88f, 1.06f, saturate(N.y));
    }

    const float shadow = SampleShadow(input.worldPos, N, input.position.xy);
    const float roughness = isRock ? 0.55f : (isGrass ? 0.92f : 0.80f);
    float3 color =
        StylizedShade(albedo, N, V, input.worldPos, shadow, roughness, 0.50f, gRamp, gPointClamp);

    // 草：视线朝太阳时的透光补色（逆光草地发亮；强度已收敛，避免远处草尖过曝成白点）
    if (isGrass) {
        const float3 sun = gFrame.sunColor.rgb * gFrame.sunDirection.w;
        const float back = saturate(dot(-V, gFrame.sunDirection.xyz));
        color += albedo * sun * (back * back * 0.34f) * shadow;
    }

    color = ApplyFog(color, input.worldPos);
    return float4(color, 1.0f);
}
