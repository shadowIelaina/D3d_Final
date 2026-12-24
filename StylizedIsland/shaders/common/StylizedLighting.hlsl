// ─────────────────────────────────────────────────────────────
// StylizedLighting.hlsl — 二次元风格化光照（对标《原神》，非旷野之息）
//   · 半兰伯特 + 3 阶 Cel 色阶（查 ramp 贴图，边界柔和但不能有锯齿）
//   · 冷蓝紫阴影 + 抬升的暗部
//   · 收敛型风格化高光块（不是写实 GGX 尾巴）
//   · 暖色边缘光（Rim）
//   · CSM 3 级阴影采样（3×3 PCF + 法线偏移 + 边缘淡出）
//   · 距离雾（与地平线色统一，产生空气透视）
// 说明：本头文件按工程约定直接声明阴影资源（t2 / s1），
//       对应 TerrainPass 根签名的 3 张连续 SRV 表与比较采样器。
// ─────────────────────────────────────────────────────────────
#ifndef SI_STYLIZED_LIGHTING_HLSL
#define SI_STYLIZED_LIGHTING_HLSL

#include "common/SharedTypes.h"
#include "common/Noise.hlsl"

Texture2DArray<float> gShadowMap : register(t2);
SamplerComparisonState gShadowSampler : register(s1);

// 冷色阴影基调（蓝紫），暗部不会脏
static const float3 SI_SHADOW_TINT = float3(0.40f, 0.47f, 0.72f);

// 从 256×8 色阶表采样一行：t∈[0,1]，row 为行号
float3 SampleRamp(Texture2D<float4> ramp, SamplerState rampSampler, float t, float row) {
    float u = saturate(t) * (255.0f / 256.0f) + 0.5f / 256.0f;
    float v = (row + 0.5f) / 8.0f;
    return ramp.SampleLevel(rampSampler, float2(u, v), 0.0f).rgb;
}

// CSM：按视距选级联
float SampleShadow(float3 worldPos, float3 N) {
    float3 L = gFrame.sunDirection.xyz;
    float viewDist = length(worldPos - gFrame.cameraPosition.xyz);

    uint cascade = 0;
    if (viewDist > gFrame.cascadeSplits.x) cascade = 1;
    if (viewDist > gFrame.cascadeSplits.y) cascade = 2;

    // 法线偏移：沿法线外推，小半径高频几何也能避免自阴影
    float normalOffset = 0.05f + viewDist * 0.0012f;
    float4 lp = mul(float4(worldPos + N * normalOffset, 1.0f), gFrame.lightViewProj[cascade]);
    float2 uv = lp.xy * float2(0.5f, -0.5f) + 0.5f;
    if (uv.x < 0.0f || uv.x > 1.0f || uv.y < 0.0f || uv.y > 1.0f) return 1.0f;

    float bias = 0.0009f + 0.0026f * (1.0f - saturate(dot(N, L)));
    float2 texel = gFrame.shadowParams.z / 2048.0f;
    float sum = 0.0f;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            sum += gShadowMap.SampleCmpLevelZero(gShadowSampler,
                                                 float3(uv + float2(x, y) * texel, cascade), lp.z - bias);
        }
    }
    sum /= 9.0f;

    // 级联边缘淡出，避免出现硬矩形接缝
    float2 e = smoothstep(float2(0.0f, 0.0f), float2(0.06f, 0.06f), uv) *
               smoothstep(float2(0.0f, 0.0f), float2(0.06f, 0.06f), 1.0f - uv);
    return lerp(1.0f, sum, e.x * e.y * gFrame.shadowParams.y);
}

// 主光照：albedo 为线性色彩（视觉可接受的显示色），返回合光后的显示色
// celBias：给半兰伯特加的偏置（0 = 原行为）。沙滩这类"低坡、背对主光就整片掉进暗阶发灰"的材质
// 用它把色阶抬回中间档，阴影里也保持沙色（冷蓝紫暗阶只属于岩石/植被）。
float3 StylizedShade(float3 albedo, float3 N, float3 V, float shadow, float roughness, float rimScale,
                     Texture2D<float4> ramp, SamplerState rampSampler, float celBias = 0.0f) {
    float3 L = gFrame.sunDirection.xyz;
    float3 sun = gFrame.sunColor.rgb * gFrame.sunDirection.w;

    float ndl = dot(N, L);
    float halfLambert = saturate(ndl * 0.5f + 0.5f + celBias);
    float cel = SampleRamp(ramp, rampSampler, halfLambert, 0.0f).r;

    float3 lit = albedo * cel * sun * shadow;

    // 环境光：地平线色与冷蓝紫混合，再抬升暗部（原神暗部不脏不死黑）
    float3 ambTint = lerp(gFrame.skyHorizon.rgb, SI_SHADOW_TINT, gFrame.ambientTint.a);
    float3 ambient = albedo * ambTint * gFrame.sunColor.a;
    ambient = lerp(ambient, albedo * ambTint * 1.55f, 0.35f);

    // 风格化高光块：用 smoothstep 切出干净的亮斑（粗糙材质几乎不反光，避免噪点闪碎）
    float3 H = normalize(L + V);
    float specPow = lerp(150.0f, 14.0f, roughness);
    float spec = pow(saturate(dot(N, H)), specPow);
    spec = smoothstep(0.18f, 0.38f, spec) * (1.0f - roughness * roughness);
    float3 specular = sun * spec * 0.45f * shadow;

    // 暖色边缘光
    float fres = pow(1.0f - saturate(dot(N, V)), 3.0f);
    float3 rim = sun * fres * saturate(ndl + 0.55f) * 0.55f * rimScale;

    return lit + ambient + specular + rim;
}

// 指数距离雾：低海拔（海面/海岸）更浓，把远处边界藏进地平线色
float3 ApplyFog(float3 color, float3 worldPos) {
    float dist = length(gFrame.cameraPosition.xyz - worldPos);
    float e = saturate((dist - gFrame.fogParams.x) / max(gFrame.fogParams.y - gFrame.fogParams.x, 1.0f));
    float fog = 1.0f - exp(-e * e * 3.0f * gFrame.fogParams.z);
    float lowAlt = saturate(1.0f - (worldPos.y + 2.0f) * 0.07f);
    fog = saturate(fog * (0.80f + 0.70f * lowAlt));
    return lerp(color, gFrame.skyHorizon.rgb, fog);
}

#endif  // SI_STYLIZED_LIGHTING_HLSL
