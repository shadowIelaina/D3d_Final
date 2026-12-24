// ─────────────────────────────────────────────────────────────
// Sky.hlsl — 解析天空：地平线 → 天顶渐变 + 太阳盘/光晕
// 全屏三角形（无顶点缓冲），输出直接写入后台缓冲（M1 尚无云，M2 加入卡通云）
// ─────────────────────────────────────────────────────────────
#include "common/SharedTypes.h"
#include "common/Common.hlsl"
#include "common/Noise.hlsl"

struct VSOutput {
    float4 position : SV_Position;
    float2 ndc : TEXCOORD0;
};

VSOutput VSMain(uint vertexId : SV_VertexID) {
    // (0,0) (2,0) (0,2) → 覆盖整屏的单个三角形
    float2 p = float2(float((vertexId << 1) & 2), float(vertexId & 2));
    float2 ndc = p * 2.0f - 1.0f;

    VSOutput o;
    o.position = float4(ndc, 0.0f, 1.0f);
    o.ndc = ndc;
    return o;
}

float4 PSMain(VSOutput input) : SV_Target {
    float3 dir = normalize(ScreenToWorldRay(input.ndc, gFrame.invViewProj));
    const float time = gFrame.cameraPosition.w;

    // 天空主渐变：地平线淡青白 → 天顶通透天蓝；指数曲线让低仰角快速离开地平线色
    // （默认机位只露出 0~10° 天空带，原来的 pow(h,0.62) 在这段几乎全是地平线色，显得灰白）
    float h = saturate(dir.y);
    float grad = 1.0f - exp(-h * 5.5f);
    float3 sky = lerp(gFrame.skyHorizon.rgb, gFrame.skyTop.rgb, grad);

    // 地平线附近一点点空气辉光（压低，避免把低空洗白）
    float horizonGlow = pow(1.0f - h, 8.0f);
    sky += gFrame.skyHorizon.rgb * horizonGlow * 0.06f;

    // 太阳：干净的圆盘 + 两层柔光晕
    float sd = saturate(dot(dir, gFrame.sunDirection.xyz));
    sky += gFrame.sunColor.rgb * pow(sd, 1400.0f) * 3.2f;
    sky += gFrame.sunColor.rgb * pow(sd, 48.0f) * 0.30f;
    sky += gFrame.sunColor.rgb * pow(sd, 6.0f) * 0.07f;

    // ── M2 云穹：视线方向投影到天空穹顶采样（uv = dir.xz / (dir.y + k)），
    //    FBM 密度 → 硬边卡通云块；亮白块面 + 淡蓝紫暗部，近地平线化进雾色 ──
    if (dir.y > 0.005f) {
        float2 cuv = dir.xz / (dir.y + 0.10f) * 1.25f + float2(time * 0.012f, time * 0.006f);
        float f = Fbm2(cuv, 5);
        // 朝太阳方向偏移采样：得到受光侧 / 背光侧的密度梯度
        float2 sunXZ = normalize(gFrame.sunDirection.xz + float2(1e-4f, 0.0f));
        float fLit = Fbm2(cuv * 0.92f + sunXZ * 0.55f + float2(11.3f, 4.7f), 4);

        // 覆盖约 1/3 天空，窄 smoothstep 得到赛璐璐式硬边云块
        float cover = smoothstep(0.505f, 0.555f, f);
        float fadeHorizon = smoothstep(0.008f, 0.045f, dir.y);  // 贴地平线淡出，避免拉丝
        float cloud = cover * fadeHorizon;

        float3 cShadow = float3(0.70f, 0.79f, 0.94f);
        float3 cLight = float3(1.00f, 0.995f, 0.985f);
        float lit = smoothstep(0.50f, 0.56f, fLit + (f - 0.5f) * 0.70f);
        float3 cloudCol = lerp(cShadow, cLight, lit);
        cloudCol += gFrame.sunColor.rgb * pow(sd, 8.0f) * 0.18f;  // 太阳附近的暖辉

        // 近地平线的云染上地平线雾色，与远处海面的雾化衔接
        float haze = 1.0f - smoothstep(0.01f, 0.08f, dir.y);
        cloudCol = lerp(cloudCol, gFrame.skyHorizon.rgb, haze * 0.70f);

        sky = lerp(sky, cloudCol, cloud);
    }

    // 地平线以下（没有地形时露出的部分）：压暗一点，避免噪点感
    float below = saturate(-dir.y * 5.0f);
    sky = lerp(sky, gFrame.skyHorizon.rgb * 0.88f, below);

    // 输出前抖动，消除 8bit 渐变色带（不是风格化颗粒）
    sky += DitherNoise(input.position.xy);
    return float4(saturate(sky), 1.0f);
}
