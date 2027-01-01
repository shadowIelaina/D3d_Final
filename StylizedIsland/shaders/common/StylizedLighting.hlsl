// ─────────────────────────────────────────────────────────────
// StylizedLighting.hlsl — 二次元风格化光照（对标《原神》，非旷野之息）
//   · 半兰伯特 + 3 阶 Cel 色阶（查 ramp 贴图，边界柔和但不能有锯齿）
//   · 冷蓝紫阴影 + 抬升的暗部
//   · 收敛型风格化高光块（不是写实 GGX 尾巴）
//   · 暖色边缘光（Rim）
//   · CSM 3 级阴影采样（V-20：中心 0/1 判定 + 半影区 Poisson Disk + 每像素旋转；
//     V-22：PCSS 遮挡体搜索，半影宽度随遮挡距离变化 —— 贴地硬、悬空软）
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

// ─────────────────────────────────────────────────────────────
// V-20 Poisson Disk 软阴影参数（改这里即可调，无需动调用点）
//   SI_SHADOW_POISSON_SAMPLES：半影区采样点数（8 / 12 / 16，取 16 点盘的前 N 个均匀子集）
//   SI_SHADOW_KERNEL_NEAR/FAR：0 级 / 2 级核半径（纹素），1 级线性插值（近实远虚）
//   SI_SHADOW_PROBE_SCALE    ：半影探针半径 = 核半径 × 该系数（>1 保证提前退出时
//                               Poisson 盘内不可能还有遮挡，避免提前退出留下硬阶梯）
// 运行时还可用 gFrame.shadowParams.z（核半径统一缩放）与 .w（1/阴影图边长）微调。
// ─────────────────────────────────────────────────────────────
#define SI_SHADOW_POISSON_SAMPLES 16
#define SI_SHADOW_KERNEL_NEAR 1.0f
#define SI_SHADOW_KERNEL_FAR 2.5f
#define SI_SHADOW_PROBE_SCALE 1.25f

// ─────────────────────────────────────────────────────────────
// V-21 级联混合参数（改这里即可调，无需动调用点）
//   SI_CASCADE_BLEND：级联交界混合带宽度，取「本级覆盖距离」的比例
//     · 0        → 关闭混合，退回 V-20 的硬切换（A/B 对比用）
//     · 0.12     → 默认：交界前 12% 距离内与下一级按距离 lerp
//   混合带完全落在本级覆盖范围内：带首权重 = 0（与本级一致），走到 split 时权重 = 1
//   （与下一级一致），越过 split 后换级且权重归 0 → 两端都连续，带首/带尾都不会留新硬边。
// ─────────────────────────────────────────────────────────────
#define SI_CASCADE_BLEND 0.12f

// ─────────────────────────────────────────────────────────────
// V-27 接收端阴影偏移（改这里即可调，无需动采样点）
//   法线偏移 = 纹素世界尺寸 × (BASE + SLOPE × tanθ)
//   深度 bias = 纹素世界尺寸 × tanθ × BIAS_TEXELS / 级联深度范围 + BIAS_CONST
//   tanθ = sqrt(1-(N·L)²) / max(N·L, 0.05)（N·L 越小越掠射，需要越大偏移）
//   · 两者都以「一个阴影纹素的真实世界尺寸」为单位（gFrame.shadowParams2 给出）：
//     换 kSize（2048/4096）或改级联半径时自动等比缩放，不再出现某种视距下过/欠偏置。
//   · BASE 太小 → 顺光面自阴影 acne（角色脚下、岩石顶面最先出现）
//   · SLOPE 太小 → 掠射面 acne / 摩尔纹（地形缓坡、树冠底部）
//   · BIAS_TEXELS/BIAS_CONST 太大 → 浮空 peter-panning（影子与物体根部脱开）
// ─────────────────────────────────────────────────────────────
#define SI_SHADOW_NORMAL_BASE 0.75f
#define SI_SHADOW_NORMAL_SLOPE 0.85f
#define SI_SHADOW_BIAS_TEXELS 1.60f
#define SI_SHADOW_BIAS_CONST 0.00030f

// ─────────────────────────────────────────────────────────────
// V-22 PCSS 真半影（改这里即可调）
//   V-20 是「固定核半径的 Poisson」：无论遮挡体贴地还是悬在头顶，半影宽度都一样，
//   所以树冠和岩石根部看起来一样软。V-22 在这之上加一步 blocker search：
//     ① 在「请求核半径 × SEARCH_SCALE」的范围内用 8 个方向探针找遮挡体，累计其深度；
//     ② 半影宽度(世界米) = (接收面到遮挡体的光向距离) × LIGHT_SIZE；
//     ③ 把宽度换成 uv 半径，并 clamp 在 [0.75, SI_PCSS_MAX_TEXELS] 纹素之间做 Poisson。
//   → 贴地的遮挡（岩石根部、角色脚下、栏杆底）半影只有 1 个纹素量级 = 硬边；
//     悬空的遮挡（树冠、鸟居横梁、屋檐）半影随高度变宽 = 虚边，这就是「近实远虚」。
//   SI_PCSS_LIGHT_SIZE：光源角尺寸（tan 值）。太阳实际约 0.0047（0.26°），直接用会几乎全硬，
//     这里取 0.10（≈5.7°）做为**风格化柔和度**，与赛璐璐的克制软阴影一致。
//   SI_PCSS_SEARCH_SCALE：遮挡搜索半径 = 请求核 × 该系数（太小找不到远遮挡、半影偏窄）。
//   SI_PCSS_MAX_TEXELS：半影上限（纹素）。V-20 的核只有 1~2.5 纹素，PCSS 必须能画得更宽，
//     否则「悬空遮挡」只会被钳回原核、等于没做；这里给 4 纹素（0 级约 0.12 m）作为上限
//     （实测 10 纹素会出大斜坡 + 颗粒，4 纹素才是「软而不糊」），
//     Poisson 仍是 16 点，宽度变大不吃额外采样，靠每像素旋转 + TAA 消噪。
//   置 SI_PCSS_SEARCH_SCALE 为 0 即退回 V-20 的固定核（A/B 对比用）。
// ─────────────────────────────────────────────────────────────
#define SI_PCSS_LIGHT_SIZE 0.16f
#define SI_PCSS_SEARCH_SCALE 3.0f
#define SI_PCSS_MAX_TEXELS 4.0f

// ─────────────────────────────────────────────────────────────
// V-23 三级阴影色阶 / V-24 阴影色相与明暗交界暖色带（改这里即可调）
//   Ramp 行 0 的三个通道就是三级色阶（生成见 RampBaker::BuildPixels，参数在 StylePack::CelRamp）：
//     R = 亮部（原 Cel 三阶，直射光走这条）
//     G = 阴影部（CSM 影内部的两档转折 —— 阴影里也有体积和转折）
//     B = 闭塞暗部（背光侧 + 被遮挡才走的最暗一档）
//   SI_SHADOW_HUE_SHIFT ：阴影部色相往冷蓝紫（SI_SHADOW_TINT）偏多少（0 = 原环境色，1 = 纯冷蓝紫）
//   SI_OCCLUSION_TINT   ：闭塞暗部色（比阴影部更深更冷；配合 Ramp 的 B 通道压低明度）
//   SI_OCCLUSION_FACE_* ：闭塞暗部只在「明显背光」的半兰伯特区间启用，避免整片阴影被压黑
//   SI_TERM_*           ：明暗交界暖色带（只乘直射光 → 只在太阳侧；窄且克制，不改整体明度）
//   SI_RIM_IN_SHADOW    ：Rim 在 CSM 阴影里的保留比例（1 = 完全不管遮挡，0 = 只在受光侧）
// 说明：阴影可见度 shadow 仍是连续乘积，所以 V-20 的软阴影边缘与 V-21 的级联混合不会被量化。
// ─────────────────────────────────────────────────────────────
#define SI_SHADOW_HUE_SHIFT 0.35f
// 批次17：明暗对比校准——阴影补光回收到中档（暗部仍可读绿但不灰亮），亮部直射提回 0.90 拉开对比
#define SI_SHADOW_AMBIENT 1.00f
#define SI_OCCLUSION_TINT float3(0.33f, 0.40f, 0.68f)
#define SI_OCCLUSION_FACE_LO 0.24f
#define SI_OCCLUSION_FACE_HI 0.56f
#define SI_TERM_POS 0.40f
#define SI_TERM_WIDTH 0.14f
#define SI_TERM_WARM float3(1.10f, 1.02f, 0.92f)
#define SI_RIM_IN_SHADOW 0.35f

// 16 点 Poisson Disk（标准盘采样序列，半径 ≤ 1；前 N 个按步长取子集也保持均匀）
static const float2 kPoissonDisk16[16] = {
    float2(-0.94201624f, -0.39906216f), float2(0.94558609f, -0.76890725f),
    float2(-0.09418410f, -0.92938870f),  float2(0.34495938f, 0.29387760f),
    float2(-0.91588581f, 0.45771432f),  float2(-0.81544232f, -0.87912464f),
    float2(-0.38277543f, 0.27676845f),  float2(0.97484398f, 0.75648379f),
    float2(0.44323325f, -0.97511554f),  float2(0.53742981f, -0.47373420f),
    float2(-0.26496911f, -0.41893023f), float2(0.79197514f, 0.19090188f),
    float2(-0.24188840f, 0.99706507f),  float2(-0.81409955f, 0.91437590f),
    float2(0.19984126f, 0.78641367f),   float2(0.14383161f, -0.14100790f),
};

// 从 256×8 色阶表采样一行：t∈[0,1]，row 为行号
float3 SampleRamp(Texture2D<float4> ramp, SamplerState rampSampler, float t, float row) {
    float u = saturate(t) * (255.0f / 256.0f) + 0.5f / 256.0f;
    float v = (row + 0.5f) / 8.0f;
    return ramp.SampleLevel(rampSampler, float2(u, v), 0.0f).rgb;
}

// 每像素旋转角：interleaved gradient noise（Jorge Jimenez）。只依赖屏幕像素坐标、不含时间项，
// 因此图案在相机静止时完全稳定（TAA 下不闪），也不会出现盘采样方向一致的重复条带。
float ShadowDiskAngle(float2 pixel) {
    return frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f)))) * 6.2831853f;
}

// 第 i 级级联的远距离（米）。第 4 个分量只在 4 级配置下写入，3 级时 ShadowPass 写 0、不参与选级
float CascadeSplit(uint i) {
    const float4 s = gFrame.cascadeSplits;
    return (i == 0u) ? s.x : ((i == 1u) ? s.y : ((i == 2u) ? s.z : s.w));
}

// 单级 CSM 采样（V-20 的三段式：中心 0/1 判定 + 仅半影区 Poisson Disk + 每像素旋转）
// 返回该级的可见度 [0,1]（1 = 完全受光）；uv 越界（该级覆盖不到）直接算全亮
float SampleCascade(float3 worldPos, float3 N, float2 pixel, uint cascade, uint cascadeCount, float viewDist) {
    const float3 L = gFrame.sunDirection.xyz;

    // V-27：偏移量以本级「一个纹素的世界尺寸」为单位等比推导（近级几毫米、远级十几毫米）
    const float texelWorld = max(gFrame.shadowParams2[cascade], 1e-5f);
    const float ndl = saturate(dot(N, L));
    const float tanTheta = sqrt(max(1.0f - ndl * ndl, 0.0f)) / max(ndl, 0.05f);

    // 法线偏移：沿法线外推。顺光面接近 0（不浮空），掠射面按 tanθ 增长（压 acne）
    const float normalOffset = texelWorld * (SI_SHADOW_NORMAL_BASE + SI_SHADOW_NORMAL_SLOPE * tanTheta);
    float4 lp = mul(float4(worldPos + N * normalOffset, 1.0f), gFrame.lightViewProj[cascade]);
    float2 uv = lp.xy * float2(0.5f, -0.5f) + 0.5f;
    if (uv.x < 0.0f || uv.x > 1.0f || uv.y < 0.0f || uv.y > 1.0f) return 1.0f;

    // 深度范围与 ShadowPass 的正交投影一致（radius*4 + 200），由纹素世界尺寸反推级联半宽
    const float cascadeRadius = texelWorld / (2.0f * gFrame.shadowParams.w);
    const float depthRange = 4.0f * cascadeRadius + 200.0f;
    const float bias =
        texelWorld * tanTheta * SI_SHADOW_BIAS_TEXELS / depthRange + SI_SHADOW_BIAS_CONST;
    const float compareDepth = lp.z - bias;
    const float texelSize = gFrame.shadowParams.w;   // 1 / 阴影图边长（2048² → 1/2048，4096² → 1/4096）
    // 核半径按级联递增（近实远虚），再乘 shadowParams.z 做统一缩放
    const float kernel = lerp(SI_SHADOW_KERNEL_NEAR, SI_SHADOW_KERNEL_FAR,
                              saturate((float)cascade / max((float)cascadeCount - 1.0f, 1.0f))) *
                         gFrame.shadowParams.z;
    const float2 radius = texelSize * kernel;

    // 级联边缘淡出 × 阴影强度（提前退出与半影采样都走同一个 fade，边界一致）
    const float2 e = smoothstep(float2(0.0f, 0.0f), float2(0.06f, 0.06f), uv) *
                     smoothstep(float2(0.0f, 0.0f), float2(0.06f, 0.06f), 1.0f - uv);
    const float fade = e.x * e.y * gFrame.shadowParams.y;

    // ── 1) 中心像素 0/1 判定 ──
    const float center = gShadowMap.SampleCmpLevelZero(gShadowSampler, float3(uv, cascade), compareDepth);

    // ── 2) 8 个半影探针（八边形，半径 = 核半径 × PROBE_SCALE）──
    // 探针环完全包住 Poisson 盘，所以「全亮 / 全暗」时直接返回与展开采样结果一致，不会留硬阶梯
    const float2 probeR = radius * SI_SHADOW_PROBE_SCALE;
    const float d = 0.70710678f;   // cos45°
    const float2 probeDirs[8] = {
        float2(1.0f, 0.0f),  float2(d, d),   float2(0.0f, 1.0f),  float2(-d, d),
        float2(-1.0f, 0.0f), float2(-d, -d), float2(0.0f, -1.0f), float2(d, -d),
    };
    float litSum = center;
    [unroll] for (uint p = 0u; p < 8u; ++p) {
        litSum += gShadowMap.SampleCmpLevelZero(gShadowSampler, float3(uv + probeDirs[p] * probeR, cascade),
                                               compareDepth);
    }
    if (litSum > 8.5f) return 1.0f;                          // 完全受光：不付 Poisson 采样
    if (litSum < 0.5f) return lerp(1.0f, 0.0f, fade);        // 完全遮挡：直接压到阴影强度

    // ── 3) 半影区：V-22 PCSS —— 先估遮挡体距离，再按距离定半影宽度，最后做 Poisson ──
    const float angle = ShadowDiskAngle(pixel);
    const float ca = cos(angle);
    const float sa = sin(angle);

    // 3a) blocker search：8 方向探针（半径 = 请求核 × SEARCH_SCALE），用 Load 直接读深度
    //     （比较采样器给不出深度值，这里按纹素坐标 Load，越界钳制，不需要额外采样器）
    float2 penumbra = radius;
    if (SI_PCSS_SEARCH_SCALE > 0.0f) {
        const float shadowSize = 1.0f / texelSize;              // 阴影图边长
        const int2 sizeI = int2(shadowSize, shadowSize);
        const float2 searchR = radius * SI_PCSS_SEARCH_SCALE;   // uv
        float blockerSum = 0.0f;
        float blockerCount = 0.0f;
        [unroll] for (uint b = 0u; b < 8u; ++b) {
            const float2 q = probeDirs[b] * searchR;
            const float2 uvB = uv + float2(q.x * ca - q.y * sa, q.x * sa + q.y * ca);
            const int2 px = clamp(int2(uvB * shadowSize), int2(0, 0), sizeI - 1);
            const float zB = gShadowMap.Load(int4(px, (int)cascade, 0));
            if (zB < compareDepth) {                 // 该探针里有比接收面更近的几何 = 遮挡体
                blockerSum += zB;
                blockerCount += 1.0f;
            }
        }
        if (blockerCount > 0.0f) {
            // 沿光线方向的世界距离（米）：投影深度差 × 本级深度范围
            const float gapMeters = max(compareDepth - blockerSum / blockerCount, 0.0f) * depthRange;
            // 半影宽度(米) → uv 半径：本级 uv 跨度对应 2×级联半径
            const float uvPerMeter = 1.0f / (2.0f * cascadeRadius);
            penumbra = clamp(gapMeters * SI_PCSS_LIGHT_SIZE * uvPerMeter, texelSize * 0.75f,
                             texelSize * SI_PCSS_MAX_TEXELS);
        }
    }

    float sum = center;
    [unroll] for (uint i = 0u; i < SI_SHADOW_POISSON_SAMPLES; ++i) {
        const uint idx = (i * 16u) / SI_SHADOW_POISSON_SAMPLES;   // 8/12/16 点均可均匀取子集
        const float2 q = kPoissonDisk16[idx] * penumbra;
        sum += gShadowMap.SampleCmpLevelZero(gShadowSampler,
                                            float3(uv + float2(q.x * ca - q.y * sa, q.x * sa + q.y * ca), cascade),
                                            compareDepth);
    }
    sum /= float(SI_SHADOW_POISSON_SAMPLES + 1u);

    return lerp(1.0f, sum, fade);
}

// CSM 选级 + V-21 交界混合
// pixel 传 SV_Position.xy（像素坐标，用于每像素旋转）
float SampleShadow(float3 worldPos, float3 N, float2 pixel) {
    const float viewDist = length(worldPos - gFrame.cameraPosition.xyz);
    const uint count = (uint)clamp(gFrame.shadowParams.x, 1.0f, (float)SI_MAX_CASCADES);

    // 选级：viewDist 越过第 i 级远距离就进第 i+1 级
    uint cascade = 0u;
    [unroll] for (uint i = 1u; i < SI_MAX_CASCADES; ++i) {
        if (i < count && viewDist > CascadeSplit(i - 1u)) cascade = i;
    }

    const float vis = SampleCascade(worldPos, N, pixel, cascade, count, viewDist);
    // 最后一级之外没有更粗的级联可混，直接返回
    if (SI_CASCADE_BLEND <= 0.0f || cascade + 1u >= count) return vis;

    // 交界混合带：落在本级远端 BLEND 比例区间内时，与下一级按距离 lerp
    const float nearD = (cascade == 0u) ? 0.0f : CascadeSplit(cascade - 1u);
    const float farD = CascadeSplit(cascade);
    const float band = max(farD - nearD, 0.001f) * SI_CASCADE_BLEND;
    const float w = saturate((viewDist - (farD - band)) / band);
    if (w <= 0.0f) return vis;

    return lerp(vis, SampleCascade(worldPos, N, pixel, cascade + 1u, count, viewDist), w);
}

// ─────────────────────────────────────────────────────────────
// V-26 云影：**未落地（2026-12-29 评估后回退）**
//   按 ROADMAP 的配方试了两版：① 复用 `Noise.hlsl` 的 `Fbm2`；② 自写 sin 哈希的值噪声。
//   两者在实机都不出画面（`--bench-view=2` 岛面平均亮度 57.00 → 56.88，只有噪声级差别），
//   而把系数临时钉成常数时画面立刻变暗（57.0 → 50.1），说明「采样→乘直射项」的接线是通的，
//   问题出在噪声场本身在这套坐标下退化（大整数坐标 + 米级域，值噪声方差被压平）。
//   结论：要做云影，得先给 `Noise.hlsl` 换一套大域可用的噪声（会影响地表斑点/水面泡沫/风场的
//   既有观感，需单独一轮 A/B），不适合顺手加。代码已回退，不留半成品。
// ─────────────────────────────────────────────────────────────

// ─────────────────────────────────────────────────────────────
// V-28 石灯点光（克制）——「多光源打架」坑的规避做法
//   只做加性的暖色补光：不查 Ramp 色阶、不另算阴影、不产生第二条明暗交界，
//   所以不会像真点光那样把已有的硬边色阶切碎（文章列的第 3 个坑）。
//   衰减 (1 - d/r)² 在半径处连续到 0，边界无硬圈；朝向项用 wrap 半兰伯特
//   （SI_POINT_FILL_WRAP 保底给背光面一点暖色，避免出现新的硬切）。
//   gFrame.pointLightPosRadius    = xyz 世界位置（灯室中心）, w 影响半径（米）
//   gFrame.pointLightColorIntensity = rgb 暖色, a 强度（0 = 关闭，未点亮石灯时全部跳过）
// ─────────────────────────────────────────────────────────────
#define SI_POINT_FILL_WRAP 0.55f

float3 LanternFill(float3 albedo, float3 worldPos, float3 N, float scale) {
    const float intensity = gFrame.pointLightColorIntensity.a * scale;
    if (intensity <= 0.001f) return float3(0.0f, 0.0f, 0.0f);
    const float3 toLight = gFrame.pointLightPosRadius.xyz - worldPos;
    const float dist = length(toLight);
    const float radius = max(gFrame.pointLightPosRadius.w, 0.01f);
    float fall = saturate(1.0f - dist / radius);
    fall *= fall;
    if (fall <= 0.0005f) return float3(0.0f, 0.0f, 0.0f);
    const float wrap = saturate(dot(N, toLight / max(dist, 1e-3f)) * 0.5f + 0.5f);
    return albedo * gFrame.pointLightColorIntensity.rgb *
           (intensity * fall * lerp(SI_POINT_FILL_WRAP, 1.0f, wrap));
}

// ─────────────────────────────────────────────────────────────
// V-43 高光滚降（正午山顶过曝）
//   问题：山顶裸岩/沙在正午（太阳强度 1.0 × Cel 最亮档 ≈0.92）+ 环境光后，合光线性值到 0.9~1.0，
//         ACES 压成一片白，细节全丢；再被 Bloom 阈值（0.82）判成发光体，糊成白雾。
//         （主因是地形 roughness 0.55 造成的「整片平地镜面高光」，已在 Terrain.hlsl 修掉；
//           这里是兜底：任何材质/光照组合都不许溢出到纯白。）
//   做法：只对「合光结果」做一段 C1 连续的指数软膝——knee 以下逐字不变（暗部/中间调/
//         硬边色阶的每一档都原样保留），以上渐近 1.0 永不溢出。因为色阶本身是分档常量，
//         同一档的像素被压缩同一比例，档与档之间仍是硬边，只是亮档之间的落差略收窄。
//   SI_HIGHLIGHT_KNEE：软膝起点（线性值）。越小越早压高光；0.62 对应「显示色约 0.8」，
//                      正好是白纸/裸岩开始丢细节的位置。
// ─────────────────────────────────────────────────────────────
#define SI_HIGHLIGHT_KNEE 0.62f

float3 HighlightShoulder(float3 c) {
    const float k = SI_HIGHLIGHT_KNEE;
    const float3 over = max(c - k, 0.0f);
    // 一级导数在 knee 处为 1（无硬折），x→∞ 渐近 1.0
    const float3 rolled = k + (1.0f - k) * (1.0f - exp(-over / (1.0f - k)));
    return min(c, rolled);   // knee 以下 returned == c
}

// 主光照：albedo 为线性色彩（视觉可接受的显示色），返回合光后的显示色
// celBias：给半兰伯特加的偏置（0 = 原行为）。沙滩这类"低坡、背对主光就整片掉进暗阶发灰"的材质
// 用它把色阶抬回中间档，阴影里也保持沙色（冷蓝紫暗阶只属于岩石/植被）。
// worldPos：世界坐标（V-28 石灯点光按距离衰减用）
// pointFill：石灯补光的缩放（1 = 全量；自发光网格传 0 → 自身不叠暖色，避免灯罩过曝）
float3 StylizedShade(float3 albedo, float3 N, float3 V, float3 worldPos, float shadow, float roughness,
                     float rimScale, Texture2D<float4> ramp, SamplerState rampSampler, float celBias = 0.0f,
                     float pointFill = 1.0f) {
#ifdef SI_SHADOW_DEBUG
    return float3(shadow, shadow, shadow);   // V-27 调试：直接把阴影可见度当灰度输出
#endif
    float3 L = gFrame.sunDirection.xyz;
    float3 sun = gFrame.sunColor.rgb * gFrame.sunDirection.w;

    float ndl = dot(N, L);
    float halfLambert = saturate(ndl * 0.5f + 0.5f + celBias);
    // V-23：行 0 三通道查表即得三级色阶（阶跃在 Ramp 生成时烘好，这里不另算阈值）
    const float3 tier = SampleRamp(ramp, rampSampler, halfLambert, 0.0f).rgb;

    // V-24：明暗交界暖色带——取主交界略偏太阳侧，且**只乘直射光**，所以阴影侧不会被提亮
    const float term = 1.0f - smoothstep(0.0f, SI_TERM_WIDTH, abs(halfLambert - SI_TERM_POS));
    const float3 termTint = lerp(float3(1.0f, 1.0f, 1.0f), SI_TERM_WARM, term);

    // 亮部：直射走 R 色阶；shadow 保持连续乘积（V-20 软边 / V-21 级联混合不受影响）
    // 批次13：受光面过亮 → 直射系数 1.0 → 0.82（亮部收回一档多，暗部不动，仍保留清晰明暗对比）
    // 批次22：按参考截图实测亮度校准（参考草地 p50≈70 / p90≈100，此前实测 p50=175 过亮 2.5 倍）
    //   直射系数 0.74 → 0.30、环境补光 1.55 → 0.62：整体压回参考图的中调饱和绿
    float3 lit = albedo * tier.r * sun * shadow * termTint * 0.18f;

    // 阴影部 → 闭塞暗部：同一个 shadow 连续过渡，软边与级联混合带上不会留新硬边
    const float shadowMix = 1.0f - shadow;
    const float occMask =
        shadowMix * (1.0f - smoothstep(SI_OCCLUSION_FACE_LO, SI_OCCLUSION_FACE_HI, halfLambert));

    // 环境光：受光侧与原版逐字一致（不动亮部观感）；阴影侧换成「冷色相 + 分档」的三级色带，
    // 逐像素按同一个 shadow 连续混合 → 软边/级联混合带上不会留新硬边
    const float3 ambTint = lerp(gFrame.skyHorizon.rgb, SI_SHADOW_TINT, gFrame.ambientTint.a);
    const float3 shadeHue = lerp(ambTint, SI_SHADOW_TINT, SI_SHADOW_HUE_SHIFT);
    const float3 shadeTone = lerp(shadeHue, SI_OCCLUSION_TINT, occMask) * lerp(tier.g, tier.b, occMask);
    float3 ambientLit = albedo * ambTint * gFrame.sunColor.a;
    ambientLit = lerp(ambientLit, albedo * ambTint * 0.80f, 0.35f);
    float3 ambientTier = albedo * shadeTone * gFrame.sunColor.a;
    ambientTier = lerp(ambientTier, albedo * shadeTone * 1.05f, 0.35f) * SI_SHADOW_AMBIENT;
    const float3 ambient = lerp(ambientLit, ambientTier, shadowMix);

    // 风格化高光块：用 smoothstep 切出干净的亮斑（粗糙材质几乎不反光，避免噪点闪碎）
    float3 H = normalize(L + V);
    float specPow = lerp(150.0f, 14.0f, roughness);
    float spec = pow(saturate(dot(N, H)), specPow);
    spec = smoothstep(0.18f, 0.38f, spec) * (1.0f - roughness * roughness);
    float3 specular = sun * spec * 0.45f * shadow;

    // 暖色边缘光（V-24：CSM 阴影里只保留一部分 → 高光块/Rim 只在受光侧起主导）
    const float fres = pow(1.0f - saturate(dot(N, V)), 3.0f);
    float3 rim = sun * fres * saturate(ndl + 0.55f) * 0.55f * rimScale * lerp(SI_RIM_IN_SHADOW, 1.0f, shadow);

    // V-43：合光后统一走高光滚降，直射+环境+高光+边缘光的峰值不再溢出到纯白
    const float3 combined = HighlightShoulder(lit + ambient + specular + rim);
    return combined + LanternFill(albedo, worldPos, N, pointFill);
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
