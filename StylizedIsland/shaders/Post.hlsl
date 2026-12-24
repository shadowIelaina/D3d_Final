// ─────────────────────────────────────────────────────────────
// Post.hlsl — M5 后处理链（全部全屏三角形，无顶点缓冲、无 DSV）
//   入口：VSFullscreen（共用顶点着色器）
//         PSSsao       半分辨率 SSAO：由主深度重建世界点与法线，半球 12 采样 + 噪声旋转 → R8
//         PSSsaoBlur   半分辨率深度双边 3×3 模糊（权重随视距差衰减）→ R8
//         PSBloomPrefilter 亮部软膝阈值提取（scene HDR → bloom0 半分辨率）
//         PSBloomDown  4-tap 盒式降采样（1/2 → 1/4 → 1/8 → 1/16）
//         PSBloomUp    3×3 tent 上采样，加法混合累加到上一级
//         PSTonemap    合成：scene × SSAO + Bloom → 线性化 → ACES → 显示空间（轻微对比/饱和补偿）→ 后台缓冲
// 绑定约定：b0 = 每帧常量（根 CBV），b1 = 每 Pass 参数（4 个根常量 gPost），
//           t0/t1/t2 = 三张独立单描述符表（调用方把任意 SRV 槽指到这三个根参数上），
//           s0 = 线性 Clamp，s1 = 点 Clamp。
// ─────────────────────────────────────────────────────────────
#include "common/SharedTypes.h"
#include "common/Common.hlsl"
#include "common/Noise.hlsl"

Texture2D<float4> gTex0 : register(t0);
Texture2D<float4> gTex1 : register(t1);
Texture2D<float4> gTex2 : register(t2);
SamplerState gLinearClamp : register(s0);
SamplerState gPointClamp : register(s1);

cbuffer PostConstants : register(b1) {
    float4 gPost;   // 每 Pass 参数（含义见各入口注释）
};

struct VSOut {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

VSOut VSFullscreen(uint vertexId : SV_VertexID) {
    // 覆盖整屏的单个三角形；uv 覆盖 [0,1]（v=0 在上）
    const float2 uv = float2(float((vertexId << 1) & 2), float(vertexId & 2));
    VSOut o;
    o.position = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, 0.0f, 1.0f);
    o.uv = uv;
    return o;
}

// 由 uv + 原始深度重建世界坐标（与 Water.hlsl 同一约定）
float3 WorldPosFromDepth(float2 uv, float rawDepth) {
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    float4 wp = mul(float4(ndc, rawDepth, 1.0f), gFrame.invViewProj);
    return wp.xyz / wp.w;
}

// 交错梯度噪声：给每个像素一个稳定的旋转角，把 SSAO 采样方向打散（不随时间闪烁）
float InterleavedGradientNoise(float2 p) {
    return frac(52.9829189f * frac(dot(p, float2(0.06711056f, 0.00583715f))));
}

// ── SSAO：t0 = 主深度（全分辨率 R32_FLOAT） ──
// gPost 未用；强度/半径取自 gFrame.postParams.z / .w（w 为半径倍率）
float PSSsao(VSOut input) : SV_Target {
    const float strength = gFrame.postParams.z;
    if (strength < 0.001f) return 1.0f;

    const float2 fullRes = gFrame.screenParams.xy;
    const int2 pix = int2(input.uv * fullRes);
    const float raw = gTex0.Load(int3(pix, 0)).r;

    const float3 cam = gFrame.cameraPosition.xyz;
    const float3 wp = WorldPosFromDepth(input.uv, raw);
    // 由深度重建法线（屏幕导数），朝向相机；放在天空早退之前，保证导数在统一控制流里求值
    float3 N = normalize(cross(ddy(wp), ddx(wp)));
    if (dot(N, cam - wp) < 0.0f) N = -N;
    if (raw >= 0.999999f) return 1.0f;   // 天空 / 云（不写深度）

    const float distCam = length(wp - cam);

    // 世界半径随视距略增（远观时仍能盖住几像素），并限制范围
    const float radius = clamp(distCam * 0.006f, 1.0f, 4.0f) * max(gFrame.postParams.w, 0.25f);
    const float3 up = abs(N.y) < 0.9f ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
    const float3 T = normalize(cross(up, N));
    const float3 B = cross(N, T);
    const float rot = InterleavedGradientNoise(float2(pix)) * 6.2831853f;

    const int kSamples = 12;
    float occ = 0.0f;
    for (int i = 0; i < kSamples; ++i) {
        const float fi = (float(i) + 0.5f) / float(kSamples);
        const float ang = fi * 12.0f + rot;                 // 黄金角螺旋方向
        const float rr = sqrt(fi);
        const float3 dir = T * (cos(ang) * rr) + B * (sin(ang) * rr) + N * sqrt(saturate(1.0f - fi));
        const float3 sp = wp + dir * radius * (0.30f + 0.70f * fi);
        const float4 clip = mul(float4(sp, 1.0f), gFrame.viewProj);
        if (clip.w <= 0.0f) continue;
        const float2 suv = clip.xy / clip.w * float2(0.5f, -0.5f) + 0.5f;
        if (suv.x < 0.0f || suv.x > 1.0f || suv.y < 0.0f || suv.y > 1.0f) continue;
        const float sraw = gTex0.Load(int3(int2(suv * fullRes), 0)).r;
        if (sraw >= 0.999999f) continue;
        const float3 swp = WorldPosFromDepth(suv, sraw);
        const float3 d = swp - wp;
        const float dist = length(d);
        if (dist < 1e-4f) continue;
        const float nd = dot(d, N) / dist;                  // 在法线方向上的遮挡量
        const float rangeCheck = saturate(1.0f - dist / radius);
        occ += (nd > 0.08f ? 1.0f : 0.0f) * rangeCheck * rangeCheck;
    }

    float ao = 1.0f - saturate(occ / float(kSamples)) * 0.90f;
    // 远距离淡出（地平线附近不做 AO，压掉噪点）
    ao = lerp(1.0f, ao, saturate(1.0f - (distCam - 550.0f) / 400.0f));
    ao = lerp(1.0f, ao, strength);
    return saturate(ao);
}

// ── SSAO 双边模糊：t0 = AO 原始（半分辨率 R8），t1 = 主深度（全分辨率） ──
// gPost.xy = 半分辨率纹素尺寸
float PSSsaoBlur(VSOut input) : SV_Target {
    const float2 texel = gPost.xy;
    const float3 cam = gFrame.cameraPosition.xyz;
    const float cRaw = gTex1.SampleLevel(gPointClamp, input.uv, 0).r;
    const float cD = cRaw >= 0.999999f ? 1e4f : length(WorldPosFromDepth(input.uv, cRaw) - cam);

    float sum = 0.0f;
    float wsum = 0.0f;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            const float2 uv = input.uv + float2(float(x), float(y)) * texel;
            const float a = gTex0.SampleLevel(gPointClamp, uv, 0).r;
            const float raw = gTex1.SampleLevel(gPointClamp, uv, 0).r;
            const float d = raw >= 0.999999f ? 1e4f : length(WorldPosFromDepth(uv, raw) - cam);
            const float wx = (x == 0) ? 2.0f : 1.0f;
            const float wy = (y == 0) ? 2.0f : 1.0f;
            const float w = wx * wy / (1.0f + abs(d - cD) * 0.6f);
            sum += a * w;
            wsum += w;
        }
    }
    return sum / max(wsum, 1e-4f);
}

// ── Bloom 亮部预过滤：t0 = 场景 HDR ──
// gPost = (源纹素 x, y, 阈值, 软膝宽度)
float4 PSBloomPrefilter(VSOut input) : SV_Target {
    const float2 texel = gPost.xy;
    const float th = gPost.z;
    const float knee = gPost.w;
    float3 c = 0.0f;
    c += gTex0.SampleLevel(gLinearClamp, input.uv + float2(-texel.x, -texel.y), 0).rgb;
    c += gTex0.SampleLevel(gLinearClamp, input.uv + float2(texel.x, -texel.y), 0).rgb;
    c += gTex0.SampleLevel(gLinearClamp, input.uv + float2(-texel.x, texel.y), 0).rgb;
    c += gTex0.SampleLevel(gLinearClamp, input.uv + float2(texel.x, texel.y), 0).rgb;
    c *= 0.25f;

    // 按亮度而非最大通道取阈值：青蓝天空的 B 通道接近 1 但亮度只有 ~0.83，
    // 用 max(r,g,b) 会让整片天空自己发光、把云和天的对比洗掉；用亮度则只有白云/白沫/高光真正发光。
    const float br = Luminance(max(c, 0.0f));
    float soft = clamp(br - th + knee, 0.0f, 2.0f * knee);
    soft = soft * soft / (4.0f * knee + 1e-5f);
    const float contrib = max(soft, br - th) / max(br, 1e-5f);
    return float4(max(c, 0.0f) * contrib, 1.0f);
}

// ── Bloom 降采样：t0 = 上一级 ──
// gPost.xy = 源纹素尺寸
float4 PSBloomDown(VSOut input) : SV_Target {
    const float2 texel = gPost.xy;
    float3 c = 0.0f;
    c += gTex0.SampleLevel(gLinearClamp, input.uv + float2(-texel.x, -texel.y), 0).rgb;
    c += gTex0.SampleLevel(gLinearClamp, input.uv + float2(texel.x, -texel.y), 0).rgb;
    c += gTex0.SampleLevel(gLinearClamp, input.uv + float2(-texel.x, texel.y), 0).rgb;
    c += gTex0.SampleLevel(gLinearClamp, input.uv + float2(texel.x, texel.y), 0).rgb;
    return float4(c * 0.25f, 1.0f);
}

// ── Bloom 上采样（加法混合到上一级）：t0 = 较小一级 ──
// gPost = (源纹素 x, y, 权重, 0)
float4 PSBloomUp(VSOut input) : SV_Target {
    const float2 texel = gPost.xy;
    float3 c = 0.0f;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            const float w = float((x == 0 ? 2 : 1) * (y == 0 ? 2 : 1));
            c += gTex0.SampleLevel(gLinearClamp, input.uv + float2(float(x), float(y)) * texel, 0).rgb * w;
        }
    }
    return float4(c * (1.0f / 16.0f) * gPost.z, 1.0f);
}

// ACES 电影级色调映射（Narkowicz 拟合），输入为线性空间
float3 AcesFilm(float3 x) {
    return saturate((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f));
}

// ── 合成 + 色调映射：t0 = 场景 HDR，t1 = bloom0，t2 = SSAO（模糊后） ──
// gFrame.postParams = (Bloom 强度, 曝光, SSAO 强度, SSAO 半径倍率)
float4 PSTonemap(VSOut input) : SV_Target {
    const float2 uv = input.uv;
    const float3 scene = gTex0.SampleLevel(gLinearClamp, uv, 0).rgb;
    const float3 bloom = gTex1.SampleLevel(gLinearClamp, uv, 0).rgb;
    const float ao = gTex2.SampleLevel(gLinearClamp, uv, 0).r;

    const float bloomStrength = gFrame.postParams.x;
    const float exposure = gFrame.postParams.y;

    float3 c = max(scene, 0.0f) * ao + max(bloom, 0.0f) * bloomStrength;

    // 显示参考色 → 线性（允许 >1，让 ACES 做高光滚降）→ 曝光 → ACES → 编码回显示空间
    c = pow(max(c, 1e-5f), 2.2f) * exposure;
    c = AcesFilm(c);
    c = pow(c, 1.0f / 2.2f);

    // ACES 会略微压平中间调：轻量对比 + 饱和补偿（数值经实机截图离线对比选定）
    c = (c - 0.5f) * 1.06f + 0.5f;
    const float l = Luminance(c);
    // ACES 对高光去饱和：青蓝天空/白云会被一起压到近白，天空发灰、云没对比。
    // 按亮度对高光回补饱和度（中性白不受影响），让天空回到风之杖式的通透青蓝。
    const float hi = smoothstep(0.58f, 0.94f, l);
    c = lerp(float3(l, l, l), c, 1.06f + 0.70f * hi);

    c += DitherNoise(input.position.xy);
    return float4(saturate(c), 1.0f);
}
