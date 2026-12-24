// ─────────────────────────────────────────────────────────────
// Water.hlsl — M4.5 风之杖 HD 风格卡通动态海水（全屏解析海面）
// 每个像素做一次"视线 × 海平面(y=0)"求交得到水面点，再用主深度缓冲判断遮挡与水深：
//   · 深度分层色：Ramp LUT 行 1（浅碧 → 深蓝）
//   · 涌浪色带：3 组长波叠加，Cel 硬边明暗带缓慢滚动（风之杖 HD 的"海面在动"）
//   · 泡沫格网：域扭曲 Voronoi 胞元边 → 细白线 + 线下一圈深蓝暗环（伟大航路标志性花纹）
//   · 顺风白浪：沿风向拉长的噪声条纹 + 涌浪波峰 → 稀疏白冠，仅深水
//   · 岸线白沫：舌状斑块 + 随水深向外脉动的同心泡沫环
//   · 小船泡沫环：由 gFrame.waterFx 给出的世界坐标画一圈随波脉动的白环
//   · 双层滚动法线 + 菲涅尔 + 收敛型太阳高光；浅水透出海床（焦散由 Terrain.hlsl 负责）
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

// 大尺度涌浪（解析长波，决定 Cel 色带与波峰白冠）：返回约 [-1,1]
float SwellField(float2 p, float t) {
    float s = 0.50f * sin(dot(p, float2(0.098f, 0.042f)) + t * 0.85f);
    s += 0.32f * sin(dot(p, float2(-0.061f, 0.134f)) - t * 0.66f + 1.7f);
    s += 0.18f * sin(dot(p, float2(0.205f, -0.152f)) + t * 1.15f + 3.1f);
    return s;
}

// Voronoi：返回 (F1, F2-F1)，F2-F1 → 0 即胞元边界（泡沫格网）
float2 VoronoiEdge(float2 p) {
    float2 n = floor(p);
    float2 f = frac(p);
    float d1 = 8.0f;
    float d2 = 8.0f;
    for (int j = -1; j <= 1; ++j) {
        for (int i = -1; i <= 1; ++i) {
            const float2 g = float2(float(i), float(j));
            const float2 o = float2(Hash21(n + g), Hash21(n + g + float2(37.0f, 17.0f)));
            const float2 r = g + o - f;
            const float d = dot(r, r);
            if (d < d1) {
                d2 = d1;
                d1 = d;
            } else if (d < d2) {
                d2 = d;
            }
        }
    }
    const float s1 = sqrt(d1);
    const float s2 = sqrt(d2);
    return float2(s1, s2 - s1);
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
    const float viewDist = length(P - cam);
    // 单像素在水面上的世界足迹（米）：远处/掠射角下很大，用来把高频花纹按屏幕空间淡出，避免拉伸撕裂
    const float2 foot2 = fwidth(P.xz);
    const float footWorld = max(foot2.x, foot2.y);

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
    float3 baseColor = gRamp.SampleLevel(gPointClamp, rampUv, 0.0f).rgb;

    // ── 涌浪 Cel 色带：长波高场切两阶（硬边 + 窄过渡），海面出现缓慢滚动的大块明暗 ──
    //    贴近地平线时波长远小于像素 → 硬边会碎成噪点，按足迹淡回均匀色
    const float swell = SwellField(p, time);
    const float swellN = saturate(swell * 0.5f + 0.5f);
    const float bandAA = 1.0f - smoothstep(0.45f, 1.80f, footWorld * 0.20f);
    const float swellBand = smoothstep(0.49f, 0.60f, swellN);
    baseColor *= lerp(0.99f, lerp(0.92f, 1.07f, swellBand), bandAA);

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

    // ── 风之杖泡沫格网：域扭曲 Voronoi 胞元边 → 细白线 + 线下一圈深蓝暗环 ──
    //    线宽按像素足迹走（屏幕空间恒定约 2~3 px，不再随距离变粗）；
    //    足迹过大（远处 / 掠射角）时整块淡出，格网不会被拉成粗白条、也不会撕裂成噪点
    const float deepMask = smoothstep(1.6f, 4.2f, waterDepth);
    const float latticeFade = (1.0f - smoothstep(90.0f, 220.0f, viewDist)) * deepMask;
    float foamLattice = 0.0f;
    if (latticeFade > 0.001f) {
        const float cell = 34.0f;  // 胞元世界尺寸（米）：大环才像风之杖的泡沫圈，小格会变成蜂窝
        const float2 drift = float2(time * 0.045f, time * 0.018f);
        const float2 warp = float2(Fbm2(p * 0.011f + float2(time * 0.008f, 3.1f), 2),
                                   Fbm2(p * 0.011f + float2(17.4f, -time * 0.010f), 2)) - 0.5f;
        const float2 q = (p + drift * cell) / cell + warp * 1.9f;
        const float2 ve = VoronoiEdge(q);
        const float aa = fwidth(ve.y);                              // 胞元边距离场的像素足迹
        const float aaFade = 1.0f - smoothstep(0.032f, 0.095f, aa); // 胞元小于约 20 px 就整块淡出
        const float wLine = max(aa * 1.30f, 0.0045f);               // ≈ 2.6 px 细线（近处下限 0.15 m）
        const float wDark = max(aa * 2.60f, 0.060f);                // 暗环稍宽于白线
        // 覆盖成片出现：大尺度噪声决定格网浓淡（不是均匀铺满）
        const float cov = smoothstep(0.38f, 0.72f, Fbm2(p * 0.017f + float2(-time * 0.007f, 7.7f), 2));
        const float vis = latticeFade * aaFade;
        const float darkRing = (1.0f - smoothstep(0.0f, wDark, ve.y)) * vis * (0.35f + 0.65f * cov);
        water = lerp(water, water * float3(0.74f, 0.83f, 0.94f), darkRing * 0.55f);
        const float latticeLine = 1.0f - smoothstep(0.0f, wLine, ve.y);
        foamLattice = latticeLine * vis * (0.10f + 0.90f * cov) * 0.80f;
    }

    // ── 顺风白浪：沿风向拉长的条纹噪声 + 涌浪波峰，只在深水、稀疏出现 ──
    //    横向频率很细，掠射角下会碎成一道道白色横线（撕裂感）→ 按像素足迹淡出
    const float2 wdir = float2(0.86f, 0.50f);
    const float2 wperp = float2(-0.50f, 0.86f);
    const float su = dot(p, wdir);
    const float sv = dot(p, wperp);
    const float streakN = Fbm2(float2(su * 0.050f - time * 0.17f, sv * 0.24f), 2);
    const float patchN = Fbm2(p * 0.028f + float2(time * 0.015f, -time * 0.010f), 2);
    const float streak = smoothstep(0.66f, 0.74f, streakN) * smoothstep(0.50f, 0.66f, patchN);
    const float crest = smoothstep(0.74f, 0.86f, swellN);
    const float streakAA = 1.0f - smoothstep(0.10f, 0.36f, footWorld * 0.30f);
    const float streakFade = (1.0f - smoothstep(140.0f, 300.0f, viewDist)) * smoothstep(3.2f, 6.5f, waterDepth) * streakAA;
    float whitecap = saturate(streak * (0.35f + 0.85f * crest)) * streakFade;

    // ── 岸线白沫：靠岸浅水带 × 大块滚动噪声 → 断续舌状斑块，再叠随水深向外脉动的同心环 ──
    const float shore = 1.0f - smoothstep(0.0f, 2.6f, waterDepth);
    const float n1raw = Fbm2(P.xz * 0.22f + float2(time * 0.06f, -time * 0.04f), 3);
    const float n2raw = Fbm2(P.xz * 0.80f - float2(time * 0.12f, time * 0.08f), 2);
    // 细碎泡沫噪声在远处会走样成白点/碎屑 → 按足迹淡回均值，远岸只剩柔和的白色泡沫带
    const float n1AA = 1.0f - smoothstep(0.25f, 0.85f, footWorld * 0.90f);
    const float n2AA = 1.0f - smoothstep(0.30f, 0.90f, footWorld * 0.80f);
    const float n1 = lerp(0.5f, n1raw, n1AA);
    const float n2 = lerp(0.5f, n2raw, n2AA);
    const float foamMask = n1 * 0.68f + n2 * 0.32f;
    const float foamField = shore * (0.18f + 1.18f * foamMask);
    float foam = smoothstep(0.56f, 0.64f, foamField);
    const float lace = smoothstep(0.82f, 0.90f, shore * (0.35f + 1.00f * n2));
    foam = saturate(max(foam, lace * 0.42f));
    // 同心泡沫环：相位随水深向外推进（时间项让环向岸/向海滚动）
    const float lapPhase = waterDepth * 4.4f - time * 1.7f + n1 * 4.5f;
    const float lapRing = smoothstep(0.58f, 0.82f, sin(lapPhase)) * (1.0f - smoothstep(1.9f, 3.0f, waterDepth));
    const float lapBroken = lapRing * smoothstep(0.32f, 0.55f, n2);
    foam = saturate(max(foam, lapBroken * 0.80f));

    // ── 小船泡沫环（风之杖：物体与水面相交处的白环）：中心/半径由每帧常量给出 ──
    const float4 wfx = gFrame.waterFx;
    if (wfx.w > 0.001f) {
        const float2 dv = P.xz - wfx.xy;
        const float db = length(dv);
        const float ang = atan2(dv.y, dv.x);
        const float pulse = 0.30f * sin(time * 1.7f + ang * 2.0f) + 0.18f * sin(time * 2.9f - ang * 3.0f);
        const float ring = 1.0f - smoothstep(0.0f, 0.55f + 0.30f * n2, abs(db - (wfx.z + pulse)));
        const float inner = (1.0f - smoothstep(wfx.z * 0.50f, wfx.z * 0.92f, db)) * smoothstep(0.40f, 0.62f, n2);
        foam = saturate(max(foam, (ring * 0.95f + inner * 0.45f) * wfx.w));
    }

    const float3 foamColor = float3(0.94f, 0.98f, 1.0f);
    const float3 latticeColor = float3(0.80f, 0.94f, 1.0f);   // 格网线用淡青白，不要纯白硬边
    water = lerp(water, foamColor, saturate(foam + whitecap * 0.85f) * 0.88f);
    water = lerp(water, latticeColor, foamLattice * 0.72f);

    // 混合系数：浅水透出海床（含焦散），深水不透明；白沫/白浪强制不透明
    float alpha = lerp(0.30f, 0.94f, saturate(waterDepth / 5.5f));
    alpha = saturate(max(alpha, saturate(foam + whitecap + foamLattice * 0.55f) * 0.95f));

    float3 color = WaterFog(water, P);
    color += DitherNoise(input.position.xy);
    return float4(saturate(color), alpha);
}
