// ─────────────────────────────────────────────────────────────
// Water.hlsl — M2 分层海水（全屏解析海面）
// 每个像素做一次"视线 × 海平面(y=0)"求交得到水面点，再用主深度缓冲判断遮挡与水深：
//   · 深度分层色：Ramp LUT 行 1（浅碧 → 深蓝）
//   · 岸线白沫带：水深阈值 × 滚动噪声，卡通式清晰边缘
//   · 双层滚动法线：低频涌浪 + 高频细浪，对波高场做有限差分
//   · 菲涅尔反射天空渐变 + 收敛型太阳高光
//   · 半透明混合：浅水透出海床（焦散由 Terrain.hlsl 负责），深水近乎不透明
// 约定：主深度为 R32_TYPELESS 资源，以 R32_FLOAT SRV 绑定在 t3（见 Renderer::CreateDepthTarget）
// ─────────────────────────────────────────────────────────────
#include "common/SharedTypes.h"
#include "common/Common.hlsl"
#include "common/Noise.hlsl"

Texture2D<float4> gRamp : register(t1);
Texture2D<float> gSceneDepth : register(t3);
SamplerState gPointClamp : register(s3);

struct VSOutput {
    float4 position : SV_Position;
    float2 ndc : TEXCOORD0;
};

VSOutput VSMain(uint vertexId : SV_VertexID) {
    // 覆盖整屏的单个三角形（无顶点缓冲）
    float2 p = float2(float((vertexId << 1) & 2), float(vertexId & 2));
    float2 ndc = p * 2.0f - 1.0f;

    VSOutput o;
    o.position = float4(ndc, 0.0f, 1.0f);
    o.ndc = ndc;
    return o;
}

// 波浪高度场：低频涌浪（缓慢向一侧滚动）+ 高频细浪（反向）
float WaterWaveHeight(float2 p, float t) {
    float h1 = Fbm2(p * 0.050f + float2(t * 0.042f, t * 0.020f), 3);
    float h2 = Fbm2(p * 0.160f + float2(-t * 0.075f, t * 0.052f), 2);
    return h1 + h2 * 0.22f;
}

// 与 StylizedLighting.hlsl::ApplyFog 相同的距离雾（水面点 y=0，低空雾更浓）
float3 WaterFog(float3 color, float3 worldPos) {
    float3 cam = gFrame.cameraPosition.xyz;
    float dist = length(cam - worldPos);
    float e = saturate((dist - gFrame.fogParams.x) / max(gFrame.fogParams.y - gFrame.fogParams.x, 1.0f));
    float fog = 1.0f - exp(-e * e * 3.0f * gFrame.fogParams.z);
    float lowAlt = saturate(1.0f - (worldPos.y + 2.0f) * 0.07f);
    fog = saturate(fog * (0.80f + 0.70f * lowAlt));
    return lerp(color, gFrame.skyHorizon.rgb, fog);
}

float4 PSMain(VSOutput input) : SV_Target {
    const float3 cam = gFrame.cameraPosition.xyz;
    const float time = gFrame.cameraPosition.w;
    const float3 dir = normalize(ScreenToWorldRay(input.ndc, gFrame.invViewProj));

    // 相机在水下/贴近水面或看向天空时没有海面可画
    if (dir.y >= -0.001f || cam.y <= 0.2f) discard;

    const float waterLevel = 0.0f;
    const float tWater = (waterLevel - cam.y) / dir.y;
    if (tWater <= 0.0f) discard;
    const float3 P = cam + dir * tWater;  // 水面交点（世界空间）

    // ── 主深度：地形在水面前 → 剔除；否则得到水深 ──
    float waterDepth = 60.0f;  // 没有地形遮挡（远景/海平面尽头）按深海处理
    const float rawDepth = gSceneDepth.Load(int3(int2(input.position.xy), 0));
    if (rawDepth < 0.999999f) {
        float4 wp = mul(float4(input.ndc, rawDepth, 1.0f), gFrame.invViewProj);
        wp.xyz /= wp.w;
        const float distScene = length(wp.xyz - cam);
        if (distScene < tWater - 0.05f) discard;  // 地形/沙丘挡在水面前
        waterDepth = max(0.0f, waterLevel - wp.y);
    }

    // ── 波浪法线：对波高场做有限差分（e 为差分步长） ──
    const float e = 1.2f;
    const float2 p = P.xz;
    const float hC = WaterWaveHeight(p, time);
    const float hX = WaterWaveHeight(p + float2(e, 0.0f), time);
    const float hZ = WaterWaveHeight(p + float2(0.0f, e), time);
    const float2 grad = float2(hX - hC, hZ - hC) / e;
    const float3 N = normalize(float3(-grad.x * 2.6f, 1.0f, -grad.y * 2.6f));
    const float3 V = -dir;

    // ── 深度分层色：Ramp LUT 行 1（浅碧透青 → 深蓝） ──
    const float depthT = saturate(waterDepth / 13.0f);
    const float2 rampUv = float2(depthT * (255.0f / 256.0f) + 0.5f / 256.0f, (1.0f + 0.5f) / 8.0f);
    const float3 baseColor = gRamp.SampleLevel(gPointClamp, rampUv, 0.0f).rgb;

    // ── 菲涅尔：用几何视角（不含波浪法线）得到平滑的水平反射色带；
    //    若用被波形扰动的法线，整个海面会被打出细碎亮斑 ──
    const float fres = pow(1.0f - saturate(-dir.y), 4.0f);
    const float reflectivity = saturate(0.03f + 0.97f * fres);
    const float3 R = reflect(dir, N);
    const float skyGrad = 1.0f - exp(-max(R.y, 0.0f) * 5.5f);  // 与 Sky.hlsl 同一渐变曲线
    const float3 skyRefl = lerp(gFrame.skyHorizon.rgb, gFrame.skyTop.rgb, skyGrad);
    float3 water = lerp(baseColor, skyRefl, reflectivity * 0.80f);

    // ── 太阳高光：只在朝向太阳的方位出现（太阳在身后时海面保持干净块面） ──
    const float3 L = gFrame.sunDirection.xyz;
    const float3 H = normalize(L + V);
    const float2 viewXZ = normalize(dir.xz + float2(1e-5f, 0.0f));
    const float2 sunXZ = normalize(L.xz + float2(1e-5f, 0.0f));
    const float towardSun = smoothstep(0.10f, 0.60f, saturate(dot(viewXZ, sunXZ)));
    float spec = pow(saturate(dot(N, H)), 380.0f);
    spec = smoothstep(0.42f, 0.72f, spec) * towardSun * gFrame.sunDirection.w;
    const float shimmer = smoothstep(0.62f, 0.86f, Fbm2(P.xz * 0.32f + float2(time * 0.22f, -time * 0.15f), 2));
    water += gFrame.sunColor.rgb * spec * (0.55f + 0.45f * shimmer) * 0.95f;

    // ── 岸线白沫：靠岸浅水带 × 大块滚动噪声 → 断续舌状斑块，不再是一整圈亮白描边 ──
    const float shore = 1.0f - smoothstep(0.0f, 2.6f, waterDepth);
    const float n1 = Fbm2(P.xz * 0.22f + float2(time * 0.06f, -time * 0.04f), 3);
    const float n2 = Fbm2(P.xz * 0.80f - float2(time * 0.12f, time * 0.08f), 2);
    const float foamMask = n1 * 0.68f + n2 * 0.32f;
    const float foamField = shore * (0.18f + 1.18f * foamMask);
    float foam = smoothstep(0.56f, 0.64f, foamField);
    const float lace = smoothstep(0.82f, 0.90f, shore * (0.35f + 1.00f * n2));
    foam = saturate(max(foam, lace * 0.42f));

    const float3 foamColor = float3(0.93f, 0.975f, 1.0f);
    water = lerp(water, foamColor, foam * 0.88f);

    // 混合系数：浅水透出海床（含焦散），深水不透明；白沫强制不透明
    float alpha = lerp(0.30f, 0.94f, saturate(waterDepth / 5.5f));
    alpha = saturate(max(alpha, foam * 0.95f));

    float3 color = WaterFog(water, P);
    color += DitherNoise(input.position.xy);
    return float4(saturate(color), alpha);
}
