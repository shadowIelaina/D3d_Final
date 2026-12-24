// ─────────────────────────────────────────────────────────────
// Terrain.hlsl — 地形 BasePass
//   splat(R=岩 R/G=沙/B=草/A=水下礁沙) 已归一化，直接按权重混合基色
//   叠加：高度渐变（草低深高黄绿）、低频斑点、顶点色 AO/色相抖动
//   光照：Cel 色阶 + 风格化高光 + 暖 Rim + CSM 阴影 + 距离雾
// ─────────────────────────────────────────────────────────────
#include "common/SharedTypes.h"
#include "common/Noise.hlsl"
#include "common/StylizedLighting.hlsl"

Texture2D<float4> gSplat : register(t0);
Texture2D<float4> gRamp : register(t1);

SamplerState gLinearWrap : register(s0);
SamplerState gPointClamp : register(s3);

struct VSInput {
    float3 position : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

struct PSInput {
    float4 position : SV_Position;
    float3 worldPos : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float4 color : TEXCOORD3;
};

PSInput VSMain(VSInput input) {
    PSInput o;
    o.position = mul(float4(input.position, 1.0f), gFrame.viewProj);
    o.worldPos = input.position;
    o.normal = input.normal;
    o.uv = input.uv;
    o.color = input.color;
    return o;
}

float4 PSMain(PSInput input) : SV_Target {
    float3 N = normalize(input.normal);
    float3 V = normalize(gFrame.cameraPosition.xyz - input.worldPos);

    // ── splat 权重（CPU 侧已归一化，这里再做一次防御性归一化） ──
    float4 splat = gSplat.Sample(gLinearWrap, input.uv);
    splat /= max(dot(splat, float4(1.0f, 1.0f, 1.0f, 1.0f)), 1e-4f);

    const float h = input.worldPos.y;
    // 低频世界坐标噪声：打破平涂，同时不产生颗粒
    float mott = Fbm2(input.worldPos.xz * 0.09f, 3);
    float mottBig = Fbm2(input.worldPos.xz * 0.022f, 3);

    // 草：低处深翠绿，高处偏黄绿（原神草地那种明快渐变）
    float3 grass = lerp(float3(0.22f, 0.58f, 0.22f), float3(0.68f, 0.86f, 0.28f), saturate((h - 2.0f) / 24.0f));
    grass = lerp(grass, float3(0.76f, 0.85f, 0.38f), mottBig * 0.22f);
    grass *= 0.96f + 0.08f * mott;

    // 沙滩：暖米白，靠近水线更亮（饱和度略高，落在阴影阶里也还是沙色而不是灰泥）
    float3 sand = lerp(float3(0.99f, 0.87f, 0.62f), float3(0.87f, 0.73f, 0.48f), mott * 0.55f);

    // 岩崖：暖浅灰，朝上的面更亮（旧版冷灰紫偏暗，山顶会糊成一块暗斑）
    float3 rock = lerp(float3(0.52f, 0.50f, 0.50f), float3(0.76f, 0.72f, 0.66f), saturate(N.y * 1.7f));
    rock *= 0.90f + 0.20f * mott;

    // 水下礁沙：浅处暖沙，深处透出青绿（M3 会被真实海水覆盖）
    float3 seabed = lerp(float3(0.80f, 0.73f, 0.55f), float3(0.09f, 0.40f, 0.60f), saturate(-h / 9.0f));

    float3 albedo = grass * splat.b + sand * splat.g + rock * splat.r + seabed * splat.a;

    // 顶点色：rgb = 明度/色相抖动，a = 凹处 AO
    albedo *= input.color.rgb;
    albedo *= lerp(0.70f, 1.0f, saturate(input.color.a));

    // ── M2 浅水焦散：只作用于水下海床（h<0），两层噪声错位得到网状亮纹 ──
    // 越浅越亮（随水深衰减）；水面半透明覆盖后能透出来
    const float underwater = saturate(-h / 1.5f) * splat.a;
    if (underwater > 0.001f) {
        const float time = gFrame.cameraPosition.w;
        const float2 cp = input.worldPos.xz * 0.16f;
        const float a = Fbm2(cp + float2(time * 0.07f, time * 0.03f), 2);
        const float b = Fbm2(cp * 1.15f + float2(11.3f - time * 0.05f, 4.7f + time * 0.06f), 2);
        const float ridge = 1.0f - saturate(abs(a - b) * 3.2f);
        const float caustic = pow(ridge, 3.0f) * underwater * saturate(1.0f + h * 0.22f);
        albedo += float3(0.55f, 0.78f, 0.62f) * caustic * 0.55f;
    }

    float roughness = saturate(splat.r * 0.55f + splat.g * 0.92f + splat.b * 0.80f + splat.a * 0.95f);
    float rimScale = saturate(splat.b * 1.15f + splat.g * 0.45f + splat.r * 0.55f);

    float shadow = SampleShadow(input.worldPos, N);
    // 沙滩朝相机的缓坡在逆光时半兰伯特偏低，会整片掉进暗阶被冷色环境光拉成灰泥；
    // 用 celBias 把沙地的色阶抬回中间档（只在有沙权重的地方生效，岩石/草不受影响）
    const float celBias = splat.g * 0.22f;
    float3 color = StylizedShade(albedo, N, V, shadow, roughness, rimScale, gRamp, gPointClamp, celBias);
    color = ApplyFog(color, input.worldPos);

    return float4(color, 1.0f);
}
