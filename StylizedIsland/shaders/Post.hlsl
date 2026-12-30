// ─────────────────────────────────────────────────────────────
// Post.hlsl — M5 后处理链（全部全屏三角形，无顶点缓冲、无 DSV）
//   入口：VSFullscreen（共用顶点着色器）
//         PSSsao       半分辨率 SSAO：由主深度重建世界点与法线，半球 12 采样 + 噪声旋转 → R8
//         PSSsaoBlur   半分辨率深度双边 3×3 模糊（权重随视距差衰减）→ R8
//         PSOutline    M5b 全屏深度/法线描边（Roberts Cross）→ 深蓝墨线 alpha 混合到 HDR 场景（随后由 TAA 抗锯齿）。
//                      在 PROP 之后、VEG 之前执行（深度里只有地形 + 道具），草叶/树冠不会进深度 → 不会被描黑边
//         PSTaa        M5b 时间抗锯齿：Halton 抖动投影 + 历史重投影（prevViewProj）+ 3×3 邻域 AABB clamp → 历史缓冲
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
    // P4 V-31：半径曲线收窄一档（近处 1.0→0.85 m、远处 4.0→3.4 m），接触缝更贴脚、远山少糊
    const float radius = clamp(distCam * 0.0055f, 0.85f, 3.4f) * max(gFrame.postParams.w, 0.25f);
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


// ── 深度重建小工具（按整数像素，越界钳制）：返回世界坐标；无几何（天空/开阔海面）时 viewW = -1 ──
float3 DepthWorldTap(int2 pix, out float viewW) {
    const int2 res = int2(gFrame.screenParams.xy);
    const int2 q = clamp(pix, int2(0, 0), res - 1);
    const float raw = gTex0.Load(int3(q, 0)).r;
    if (raw >= 0.999999f) {
        viewW = -1.0f;
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float2 uv = (float2(q) + 0.5f) * gFrame.screenParams.zw;
    const float3 wp = WorldPosFromDepth(uv, raw);
    viewW = mul(float4(wp, 1.0f), gFrame.viewProj).w;   // 视空间深度（clip.w，抖动不改变 w）
    return wp;
}

// 深度重建法线（中心差分，交叉相邻像素），朝向相机；邻域含天空时返回 (0,0,0) 表示无效
float3 DepthNormalAt(int2 pix, float3 wpCenter) {
    float wl, wr, wu, wd;
    const float3 pl = DepthWorldTap(pix + int2(-1, 0), wl);
    const float3 pr = DepthWorldTap(pix + int2(1, 0), wr);
    const float3 pu = DepthWorldTap(pix + int2(0, -1), wu);
    const float3 pd = DepthWorldTap(pix + int2(0, 1), wd);
    if (wl < 0.0f || wr < 0.0f || wu < 0.0f || wd < 0.0f) return float3(0.0f, 0.0f, 0.0f);
    float3 n = normalize(cross(pd - pu, pr - pl));
    if (dot(n, gFrame.cameraPosition.xyz - wpCenter) < 0.0f) n = -n;
    return n;
}

float RelativeDepthDiff(float a, float b) {
    if (a < 0.0f && b < 0.0f) return 0.0f;
    if (a < 0.0f || b < 0.0f) return 1.0f;
    return abs(a - b) / max(min(a, b), 1.0f);
}

// ── M5b 全屏深度/法线描边（Roberts Cross）：t0 = 主深度（R32_FLOAT） ──
// gPost.x = 描边强度（0 = 关）；输出 (墨色 rgb, 覆盖 alpha)，由 SrcAlpha/InvSrcAlpha 混合盖到场景 HDR 上。
// 只描「露出水面且深度缓冲里有几何」的像素：天空 / 开阔海面跳过；水下海床不描边（既被半透明海水盖住，
// 也会在地形网格边界的水里画出一圈假线）。法线边只在近中景生效（80~240 m 淡出）。
// 管线位置：在植被之前执行 → 深度图里没有草/树，细草叶不会被当成深度不连续处整株描成墨色。
float4 PSOutline(VSOut input) : SV_Target {
    const float strength = gPost.x;
    if (strength < 0.001f) discard;
    const int2 res = int2(gFrame.screenParams.xy);
    const int2 pix = clamp(int2(input.uv * res), int2(0, 0), res - 1);
    float wC;
    const float3 wpC = DepthWorldTap(pix, wC);
    if (wC <= 0.0f) discard;          // 天空 / 开阔海面（无几何）
    if (wpC.y < 0.02f) discard;       // 水下海床

    float w1, w2, w3;
    const float3 p1 = DepthWorldTap(pix + int2(1, 1), w1);
    const float3 p2 = DepthWorldTap(pix + int2(1, 0), w2);
    const float3 p3 = DepthWorldTap(pix + int2(0, 1), w3);
    const float d01 = RelativeDepthDiff(wC, w1);
    const float d23 = RelativeDepthDiff(w2, w3);
    float depthEdge = smoothstep(0.035f, 0.10f, max(d01, d23));
    // 与天空/开阔海面相邻的轮廓（岛体/山脊剪影）稍收一点，避免海岸线过重
    if (w1 < 0.0f || w2 < 0.0f || w3 < 0.0f) depthEdge *= 0.78f;

    float normalEdge = 0.0f;
    const float nearFade = 1.0f - smoothstep(80.0f, 240.0f, wC);
    if (nearFade > 0.001f && depthEdge < 0.999f) {
        const float3 n0 = DepthNormalAt(pix, wpC);
        const float3 n1 = DepthNormalAt(pix + int2(1, 1), p1);
        const float3 n2 = DepthNormalAt(pix + int2(1, 0), p2);
        const float3 n3 = DepthNormalAt(pix + int2(0, 1), p3);
        if (dot(n0, n0) > 0.5f && dot(n1, n1) > 0.5f && dot(n2, n2) > 0.5f && dot(n3, n3) > 0.5f) {
            const float nd = 1.0f - min(dot(n0, n1), dot(n2, n3));   // 折痕处两组对角线法线都不同
            normalEdge = smoothstep(0.35f, 0.80f, nd) * nearFade;
        }
    }
    // P4 V-32：远景描边按距离淡出——文章坑「远处描边糊成一片」。
    //   深度边是 1 px 的 Roberts Cross，与距离无关，远山上每块碎石/树冠的剪影都会各画一根，
    //   密度一高就成黑网；这里让 40 m 外逐渐淡到 45%（岛体剪影仍可读，细节不再抢眼）。
    //   法线边本来就有 80~240 m 淡出（nearFade），再叠这一层只会更干净。
    const float farFade = lerp(1.0f, 0.45f, smoothstep(40.0f, 320.0f, wC));
    const float edge = saturate(max(depthEdge, normalEdge) * strength * farFade);
    return float4(0.10f, 0.12f, 0.24f, edge);   // 与几何描边壳同色系的深蓝墨色
}

// ── M5b TAA 时间抗锯齿：t0 = 当前 HDR 场景（已抖动投影），t1 = 上一帧历史（rgb=解码色, a=归一化视深），t2 = 主深度 ──
// gPost = (1/宽, 1/高, 历史可用 0/1, 0)；gFrame.taaParams = (历史权重, 上一帧可用, 当前抖动 NDC x/y)，
// gFrame.taaParams2 = (上一帧抖动 NDC x/y, TAA 开关, 0)；gFrame.prevViewProj = 上一帧未抖动 viewProj。
// 约定：uv 相对 NDC 的偏移 = (ndc.x*0.5, -ndc.y*0.5)；当前帧像素对应未抖动位置 uv - curJuv，
// 上一帧落在 uvPrev = unjitteredPrevUv + prevJuv。
float4 PSTaa(VSOut input) : SV_Target {
    const float2 uv = input.uv;
    const float2 res = gFrame.screenParams.xy;
    const int2 pix = clamp(int2(uv * res), int2(0, 0), int2(res) - 1);
    const float3 cur = max(gTex0.Load(int3(pix, 0)).rgb, 0.0f);

    // 3×3 邻域 AABB：把历史色夹到当前帧局部颜色范围内，抑制拖影 / 边缘闪烁
    float3 cmin = cur;
    float3 cmax = cur;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            const int2 q = clamp(pix + int2(x, y), int2(0, 0), int2(res) - 1);
            const float3 c = max(gTex0.Load(int3(q, 0)).rgb, 0.0f);
            cmin = min(cmin, c);
            cmax = max(cmax, c);
        }
    }

    const float raw = gTex2.Load(int3(pix, 0)).r;
    const float3 cam = gFrame.cameraPosition.xyz;
    const float2 curJuv = float2(gFrame.taaParams.z * 0.5f, -gFrame.taaParams.w * 0.5f);
    const float2 prevJuv = float2(gFrame.taaParams2.x * 0.5f, -gFrame.taaParams2.y * 0.5f);

    float2 prevUv = uv - curJuv + prevJuv;   // 无穷远（天空）只差抖动偏移
    float curW = 0.0f;                       // 0 = 天空 / 开阔海面（历史 alpha 同样记 0）
    bool ok = true;
    if (raw < 0.999999f) {
        const float3 wp = WorldPosFromDepth(uv, raw);
        curW = mul(float4(wp, 1.0f), gFrame.viewProj).w;
        const float4 pc = mul(float4(wp, 1.0f), gFrame.prevViewProj);
        ok = pc.w > 0.0f;
        prevUv = pc.xy / max(pc.w, 1e-4f) * float2(0.5f, -0.5f) + 0.5f + prevJuv;
    } else {
        // 深度缓冲里没有几何：若视线落在海平面 y=0 上，按水面点重投影（水面不写深度但世界位置确定）；否则按无穷远
        const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
        const float3 dir = normalize(ScreenToWorldRay(ndc, gFrame.invViewProj));
        if (dir.y < -0.001f && cam.y > 0.2f) {
            const float tHit = -cam.y / dir.y;
            const float4 pc = mul(float4(cam + dir * tHit, 1.0f), gFrame.prevViewProj);
            ok = pc.w > 0.0f;
            prevUv = pc.xy / max(pc.w, 1e-4f) * float2(0.5f, -0.5f) + 0.5f + prevJuv;
        }
    }
    ok = ok && prevUv.x > 0.0f && prevUv.x < 1.0f && prevUv.y > 0.0f && prevUv.y < 1.0f;

    const float4 hist = gTex1.SampleLevel(gLinearClamp, saturate(prevUv), 0);
    const float curWn = saturate(curW / 2400.0f);        // far = 2400 m
    const float histWn = saturate(hist.a);
    // 历史深度一致性：视深差超过当前 4% 视为遮挡变化 / 不连续，丢弃历史
    const bool depthOk = abs(histWn - curWn) <= 0.04f * max(curWn, 0.02f) + 0.0005f;

    const bool prevUsable = gFrame.taaParams.y > 0.5f && gPost.z > 0.5f;
    float histWeight = gFrame.taaParams.x * (prevUsable && ok && depthOk ? 1.0f : 0.0f);
    // 镜头快速移动（重投影位移大）时降低历史权重，避免拖影
    const float movePx = length((prevUv - uv) * res);
    histWeight = saturate(histWeight * lerp(1.0f, 0.55f, saturate(movePx / 24.0f)));

    const float3 histUse = (histWeight > 0.001f) ? clamp(hist.rgb, cmin, cmax) : cur;
    const float3 outColor = lerp(cur, histUse, histWeight);
    return float4(max(outColor, 0.0f), curWn);   // alpha 存当前帧视深，供下一帧做深度一致性判断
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
// ─────────────────────────────────────────────────────────────
// V-30 体积光 / 太阳光柱：**未落地（2026-12-29 评估后回退）**
//   做法试过屏幕空间径向累加 Bloom（10 次半分辨率采样、以太阳屏幕位置为中心、屏幕边缘淡出），
//   实机对着太阳方位拍图（临时把 `--bench-view=4` 的 yaw 改到太阳方位 3.8616）：
//   天空区域均值 180.37、≥240 占比 23.34%，与关闭时 180.37 / 23.36% 完全一致 —— 光柱不可见。
//   根因：天空 Pass 不画太阳本体（没有太阳盘），Bloom 里只有云和天空，径向累加找不到"光源核心"，
//   而屏幕空间光柱必须有一个落在画面里的高亮核心才能成柱。
//   结论：要做成，得先加太阳盘，或改成沿深度步进的世界空间体积光（独立 Pass + 遮挡 + 抖动去噪）。
//   代码已回退，不留半成品。
// ─────────────────────────────────────────────────────────────

// ── 主合成（scene × SSAO + Bloom → 线性化 → ACES → 显示空间）──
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
