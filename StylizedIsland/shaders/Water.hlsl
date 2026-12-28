// ─────────────────────────────────────────────────────────────
// Water.hlsl — M5a 风之杖 HD 风格卡通动态海水（全屏解析海面）
// 每个像素做一次"视线 × 海平面(y=0)"求交得到水面点，再用主深度缓冲判断遮挡与水深：
//   · 深度分层色：Ramp LUT 行 1（浅碧 → 深蓝）
//   · 多尺度涌浪色带：近/中/远三组"顺风拉长 + 横向弯曲"的方向波按像素足迹逐级交棒，
//     Cel 硬边明暗带 + 波峰偏青 + 波峰亮青边，从岸边一直到地平线都有"海面在动"的层次
//   · 泡沫格网：域扭曲 Voronoi 胞元边 → 细白线 + 线下一圈深蓝暗环（伟大航路标志性花纹）
//   · 多尺度顺风白浪：近/中两层条纹 + 沿涌浪波峰的细白冠线（等值线，线宽按 fwidth 走），稀疏白沫，仅深水
//   · 岸线白沫：舌状斑块 + 随水深向外脉动的同心泡沫环
//   · 小船泡沫环：由 gFrame.waterFx 给出的世界坐标画一圈随波脉动的白环
//   · 船尾航迹（A-06）：gWake 24 点环形缓冲（0.12 s 采样、寿命 2.5 s），
//     每点画一个随年龄扩大并渐隐的泡沫斑，点间距 ≈1.1 m 自然连成弧形尾迹
//   · 双层滚动法线 + 风之杖式反射（保留海水本色，不整片映成浅色天空）+ 收敛型太阳高光
//   · 海雾：向偏蓝的海天交界色收敛，而不是天空地平线的浅色
// 约定：主深度为 R32_TYPELESS 资源，以 R32_FLOAT SRV 绑定在 t3（见 Renderer::CreateDepthTarget）
// ─────────────────────────────────────────────────────────────
#include "common/SharedTypes.h"
#include "common/Common.hlsl"
#include "common/Noise.hlsl"
// V-25：水面接收阴影直接复用地形/植被/道具的 V-20 软阴影 + V-21 级联混合实现
//       （该头文件声明 t2 阴影数组与 s1 比较采样器；WaterPass 根签名已同步挂上 s1）
#include "common/StylizedLighting.hlsl"

Texture2D<float4> gRamp : register(t1);
Texture2D<float> gSceneDepth : register(t3);
SamplerState gPointClamp : register(s3);

// ── V-25 水面接收阴影（改这两个数即可调观感，不需要重编 C++） ──
//   强度取 0.75 → 影内亮度约 −20%，与 V-23 地形/植被阴影的 −21% 对齐；
//   色相只压 R/G、B 略保 → 影内水体偏冷蓝，泡沫也一起变成冷白（不会发灰）。
#define SI_WATER_SHADOW_STRENGTH 0.75f
#define SI_WATER_SHADOW_TINT float3(0.62f, 0.76f, 0.95f)

// ── A-06 船尾航迹常量（b1，与 src/passes/WaterPass.h 的 WakeConstantsCB 布局逐字节一致） ──
struct WakePoint {
    float x;      // 世界 XZ
    float z;
    float birth;  // 采样时刻（秒）
    float pad;
};
cbuffer gWake : register(b1) {
    uint  wakeCount;     // 有效点数（≤24）
    float wakeNow;       // 当前时间（秒）
    float wakeLife;      // 寿命 2.5 s
    float wakeInterval;  // 采样间隔 0.12 s
    WakePoint wakePoints[24];
};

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

// 多尺度涌浪（解析方向波）：近/中/远三组，按像素足迹逐级淡出 —— 近波分辨不出来时远波接替，
// 所以海面从岸边到地平线一直有 Cel 明暗带，而不是淡成一个平面。
// 每组 = 顺风方向的主波（波峰线横跨风向）+ 横向弯曲项（波峰线呈波浪形，不是笔直平行线）
//        + 一条斜交次波 + 一条短波，避免出现规则条纹。返回约 [-1,1]
float SwellField(float2 p, float t, float footWorld) {
    const float wNear = 1.0f - smoothstep(0.09f, 0.30f, footWorld * 0.105f);   // λ≈60m，约 600m 处交棒
    const float wMid = 1.0f - smoothstep(0.09f, 0.30f, footWorld * 0.034f);    // λ≈190m，约 1000m 处交棒
    const float wFar = 1.0f - smoothstep(0.09f, 0.30f, footWorld * 0.0135f);   // λ≈470m，一直撑到雾线

    const float2 wdir = float2(0.86f, 0.50f);
    const float2 wperp = float2(-0.50f, 0.86f);
    const float su = dot(p, wdir);
    const float sv = dot(p, wperp);

    const float nearS = 0.62f * sin(su * 0.105f + 2.6f * sin(sv * 0.024f + 0.35f) + t * 0.85f)
                      + 0.26f * sin(su * 0.058f - sv * 0.034f + 1.5f * sin(sv * 0.016f + 1.9f) - t * 0.52f + 1.7f)
                      + 0.12f * sin(su * 0.190f + sv * 0.060f + t * 1.30f + 3.1f);
    const float midS = 0.60f * sin(su * 0.034f + 2.6f * sin(sv * 0.0085f + 0.8f) + t * 0.44f + 0.6f)
                     + 0.28f * sin(su * 0.021f - sv * 0.012f + 2.0f * sin(sv * 0.0070f + 2.3f) - t * 0.31f + 2.4f)
                     + 0.12f * sin(su * 0.061f + sv * 0.022f + t * 0.66f + 4.2f);
    const float farS = 0.60f * sin(su * 0.0135f + 3.0f * sin(sv * 0.0038f + 1.2f) + t * 0.21f + 1.1f)
                     + 0.28f * sin(su * 0.0086f - sv * 0.0046f + 2.4f * sin(sv * 0.0030f + 3.0f) - t * 0.15f + 3.6f)
                     + 0.12f * sin(su * 0.0250f + sv * 0.0090f + t * 0.28f + 5.3f);

    const float wsum = max(wNear + wMid + wFar, 1e-3f);
    return (nearS * wNear + midS * wMid + farS * wFar) / wsum;
}

// 顺风白浪条纹（单层）：沿风向拉长；横向频率 fv 决定噪声的像素足迹 ——
// 阈值边缘按足迹放宽（远处软成泡沫斑块而不是闪烁噪点），足迹过大整层淡出
float WindStreak(float2 p, float t, float fu, float fv, float th, float footWorld) {
    const float2 wdir = float2(0.86f, 0.50f);
    const float2 wperp = float2(-0.50f, 0.86f);
    const float su = dot(p, wdir);
    const float sv = dot(p, wperp);
    const float n = Fbm2(float2(su * fu - t * fu * 3.2f, sv * fv + t * 0.010f), 2);
    const float w = 0.022f + 0.30f * footWorld * fv;
    const float fade = 1.0f - smoothstep(0.055f, 0.14f, footWorld * fv);
    return smoothstep(th - w, th + w, n) * fade;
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

// 海雾：比地形雾更轻（远海保持蓝色），且向偏蓝的海天交界色收敛 ——
// 若直接混到天空地平线的浅色，远海会被洗成一个平面
float3 WaterFog(float3 color, float3 worldPos) {
    float3 cam = gFrame.cameraPosition.xyz;
    float dist = length(cam - worldPos);
    float e = max(dist - gFrame.fogParams.x, 0.0f) / max(gFrame.fogParams.y - gFrame.fogParams.x, 1.0f);
    float fog = 1.0f - exp(-e * e * 1.15f * gFrame.fogParams.z);
    float lowAlt = saturate(1.0f - (worldPos.y + 2.0f) * 0.07f);
    const float3 seaHaze = lerp(gFrame.skyHorizon.rgb, float3(0.22f, 0.50f, 0.90f), 0.70f);
    return lerp(color, seaHaze, saturate(fog * (0.62f + 0.52f * lowAlt)));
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

    // ── V-25 水面接收阴影：采样点 = 水面交点（抬 2 cm），法线固定为 up ──
    //    · 与地形/植被/道具调用同一个 SampleShadow → V-20 软阴影（半影 Poisson + 每像素旋转）
    //      与 V-21 级联交界混合在水面上逐像素一致，不会多出新硬边；
    //    · 法线固定 up 而不是波浪法线：bias / normalOffset 不随波高动画逐帧变化，半影里不会读出闪烁；
    //    · 阴影图里没有水面本身（不投水），所以浅滩不会被海床误遮；远处超出级联覆盖时 uv 越界直接算全亮。
    const float shadowVis = SampleShadow(float3(P.x, 0.02f, P.z), float3(0.0f, 1.0f, 0.0f), input.position.xy);
    const float shadowMask = (1.0f - shadowVis) * SI_WATER_SHADOW_STRENGTH;

    // ── 深度分层色：Ramp LUT 行 1（浅碧透青 → 深蓝） ──
    const float depthT = saturate(waterDepth / 13.0f);
    const float2 rampUv = float2(depthT * (255.0f / 256.0f) + 0.5f / 256.0f, (1.0f + 0.5f) / 8.0f);
    float3 baseColor = gRamp.SampleLevel(gPointClamp, rampUv, 0.0f).rgb;

    // ── 菲涅尔：用几何视角（不含波浪法线）得到平滑的反射色带；
    //    风之杖式反射：只混入一部分天空色，其余保留海水本色 —— 否则掠射角整片海面会被洗成浅色天空 ──
    const float fres = pow(1.0f - saturate(-dir.y), 4.0f);
    const float reflectivity = saturate(0.03f + 0.97f * fres);
    const float3 R = reflect(dir, N);
    const float skyGrad = 1.0f - exp(-max(R.y, 0.0f) * 5.5f);  // 与 Sky.hlsl 同一渐变曲线
    const float3 skyRefl = lerp(gFrame.skyHorizon.rgb, gFrame.skyTop.rgb, skyGrad);
    const float3 seaRefl = lerp(baseColor * 1.18f, skyRefl, 0.34f);
    float3 water = lerp(baseColor, seaRefl, reflectivity * 0.58f);

    // ── 深海大块色调起伏：很低的频率，打破"一块平涂蓝" ──
    const float deepRaw = Fbm2(p * 0.0042f + float2(time * 0.004f, -time * 0.002f), 2);
    const float deepVar = lerp(0.5f, deepRaw, 1.0f - smoothstep(0.05f, 0.15f, footWorld * 0.0042f));
    water *= lerp(0.97f, 1.03f, deepVar);

    // ── 多尺度涌浪 Cel 色带：硬边明暗带缓慢滚动；边缘宽度随像素足迹略放宽，远处不闪 ──
    const float swell = SwellField(p, time, footWorld);
    const float swellN = saturate(swell * 0.5f + 0.5f);
    const float bandEdge = lerp(0.045f, 0.085f, saturate(footWorld * 0.12f));
    const float swellBand = smoothstep(0.50f - bandEdge, 0.52f + bandEdge, swellN);
    // 陡视角（俯视 60°+）压低色带/白浪对比：垂直往下看时整屏硬边色块会读成"碎块迷彩"，掠射角保持全强度
    // steepT：1=掠射/默认视角，0=正上方垂直俯视（只在 0~20° 的陡视角区间快速压低，45° 以下基本不衰减）
    const float steepT = smoothstep(0.03f, 0.38f, 1.0f - (-dir.y));
    const float steepFade = lerp(0.10f, 1.0f, steepT);
    water *= lerp(1.0f - 0.06f * steepFade, 1.0f + 0.08f * steepFade, swellBand);   // 波谷略压暗 / 波峰提亮
    water = lerp(water, float3(0.10f, 0.40f, 0.84f), swellBand * 0.06f * steepFade); // 波峰偏青亮
    const float crestRim = smoothstep(0.78f, 0.86f, swellN) * (1.0f - smoothstep(0.08f, 0.20f, footWorld * 0.05f));
    water = lerp(water, float3(0.30f, 0.62f, 0.95f), crestRim * 0.08f * steepFade); // 波峰顶部一条亮青边

    // ── 太阳高光：只在朝向太阳的方位出现（太阳在身后时海面保持干净块面） ──
    //    V-25：高光是直射分量，影子里直接按 shadowVis 收敛到 0（岸边树影/船影里不再有碎钻闪光）
    const float3 L = gFrame.sunDirection.xyz;
    const float3 H = normalize(L + V);
    const float2 viewXZ = normalize(dir.xz + float2(1e-5f, 0.0f));
    const float2 sunXZ = normalize(L.xz + float2(1e-5f, 0.0f));
    const float towardSun = smoothstep(0.10f, 0.60f, saturate(dot(viewXZ, sunXZ)));
    float spec = pow(saturate(dot(N, H)), 380.0f);
    spec = smoothstep(0.42f, 0.72f, spec) * towardSun * gFrame.sunDirection.w * shadowVis;
    const float shimmer = smoothstep(0.62f, 0.86f, Fbm2(P.xz * 0.32f + float2(time * 0.22f, -time * 0.15f), 2));
    water += gFrame.sunColor.rgb * spec * (0.55f + 0.45f * shimmer) * 0.95f;

    // ── 风之杖泡沫格网：域扭曲 Voronoi 胞元边 → 细白线 + 线下一圈深蓝暗环 ──
    //    线宽按像素足迹走（屏幕空间恒定约 2~3 px，不再随距离变粗）；
    //    胞元小于约 20 px 时由 aaFade 整块淡出，格网不会被拉成粗白条、也不会撕裂成噪点
    const float deepMask = smoothstep(1.6f, 4.2f, waterDepth);
    const float latticeFade = (1.0f - smoothstep(70.0f, 190.0f, viewDist)) * deepMask;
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
        const float wLine = max(aa * 1.15f, 0.0040f);               // ≈ 2.3 px 细线（近处下限 0.14 m）
        const float wDark = max(aa * 2.20f, 0.050f);                // 暗环稍宽于白线
        // 浓淡变化：大尺度噪声决定格网浓淡（阈值放宽，线条基本连续、不再断成碎段）
        const float cov = smoothstep(0.34f, 0.68f, Fbm2(p * 0.017f + float2(-time * 0.007f, 7.7f), 2));
        const float vis = latticeFade * aaFade;
        const float darkRing = (1.0f - smoothstep(0.0f, wDark, ve.y)) * vis * (0.35f + 0.65f * cov);
        water = lerp(water, water * float3(0.74f, 0.83f, 0.94f), darkRing * 0.30f);
        const float latticeLine = 1.0f - smoothstep(0.0f, wLine, ve.y);
        foamLattice = latticeLine * vis * (0.08f + 0.92f * cov) * 0.52f;
    }

    // ── 顺风白浪：近/中两层条纹按像素足迹淡出（远处会糊成团的噪声斑块已弃用），
    //    远海改由"波峰白沫"承担：只在涌浪峰顶（swellN 高值区）覆一层断续泡沫斑，由沿风向的中尺度噪声打散，
    //    噪声随像素足迹淡回 0.5 → 远处白沫自然退场。**不要**用 swellN 等值线画细线：
    //    远波等值线会闭合成长圆环，实机里像"海面漂着白圈" ──
    const float patchN = Fbm2(p * 0.0075f + float2(time * 0.010f, -time * 0.006f), 2);
    const float patch = smoothstep(0.48f, 0.66f, patchN);
    float streak = WindStreak(p, time, 0.0500f, 0.2400f, 0.670f, footWorld);
    streak = max(streak, WindStreak(p, time, 0.0220f, 0.0950f, 0.670f, footWorld) * 0.90f);
    const float crest = smoothstep(0.66f, 0.84f, swellN);
    const float2 swDir = float2(0.86f, 0.50f);
    const float2 swPerp = float2(-0.50f, 0.86f);
    const float suW = dot(p, swDir);
    const float svW = dot(p, swPerp);
    const float breakupRaw = Fbm2(float2(suW * 0.030f - time * 0.10f, svW * 0.045f), 2);
    const float breakupAA = 1.0f - smoothstep(0.035f, 0.10f, footWorld * 0.045f);
    const float breakup = smoothstep(0.52f, 0.68f, lerp(0.5f, breakupRaw, breakupAA));
    const float crestTop = smoothstep(0.80f, 0.90f, swellN);
    const float crestFoam = crestTop * breakup * 0.55f;
    const float whitecap = max(streak * patch * (0.28f + 0.82f * crest), crestFoam) * smoothstep(3.2f, 6.5f, waterDepth)
                         * lerp(0.10f, 1.0f, steepT);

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

    // ── 船尾航迹（A-06）：24 点环形缓冲，每点一个随年龄扩大并渐隐的泡沫斑 ──
    //    采样间隔 0.12 s、航速 9 m/s → 点间距 ≈1.1 m，半宽 0.55 m 起步 → 相邻斑块自然重叠连成弧形尾迹；
    //    半宽随年龄扩到 2.8 m（V 形扩散感），透明度 (1-t)² 渐隐；破碎度随年龄上升（老航迹断成碎沫）
    float wakeFoam = 0.0f;
    if (wakeCount > 0u) {
        for (uint wi = 0u; wi < wakeCount; ++wi) {
            const float age = wakeNow - wakePoints[wi].birth;
            const float t = age / wakeLife;
            if (t < 0.0f || t >= 1.0f) continue;
            const float dbw = length(P.xz - float2(wakePoints[wi].x, wakePoints[wi].z));
            const float halfW = lerp(0.55f, 2.8f, t);
            const float band = smoothstep(halfW, halfW * 0.35f, dbw);
            const float fade = (1.0f - t) * (1.0f - t * 0.55f);
            // 破碎：复用岸线泡沫的 n2（含像素足迹 AA），阈值随年龄下降 → 新航迹连续、老航迹碎
            const float brk = smoothstep(0.34f - 0.22f * t, 0.60f, lerp(0.5f, n2, saturate(footWorld * 1.1f)));
            wakeFoam = max(wakeFoam, band * fade * lerp(0.60f, 1.0f, brk));
        }
        foam = saturate(max(foam, wakeFoam * 0.88f));
    }

    const float3 foamColor = float3(0.94f, 0.98f, 1.0f);
    const float3 latticeColor = float3(0.80f, 0.94f, 1.0f);   // 格网线用淡青白，不要纯白硬边
    water = lerp(water, foamColor, saturate(foam + whitecap * 0.85f) * 0.88f);
    water = lerp(water, latticeColor, foamLattice * 0.72f);

    // ── V-25：落在阴影里的水体整体压暗并偏冷（泡沫/格网/反射一起走冷调，浪尖不残留亮块）──
    //    只乘颜色、不动 alpha → 浅水透明度与反射混合比例保持原样；
    //    shadowMask 由连续的 SampleShadow 结果派生，所以影边是 V-20 的半影渐变，不是新的硬边。
    water *= lerp(float3(1.0f, 1.0f, 1.0f), SI_WATER_SHADOW_TINT, shadowMask);

    // 混合系数：浅水透出海床（含焦散），深水不透明；白沫/白浪强制不透明
    float alpha = lerp(0.30f, 0.985f, saturate(waterDepth / 5.5f));
    alpha = saturate(max(alpha, saturate(foam + whitecap + foamLattice * 0.55f) * 0.95f));

    float3 color = WaterFog(water, P);
    color += DitherNoise(input.position.xy);
    return float4(saturate(color), alpha);
}
