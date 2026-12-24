// ─────────────────────────────────────────────────────────────
// CloudBillboard.hlsl — M2 视差云团（相机朝向 quad，每朵 2 三角形）
// 造型与体积感全部在片元里生成，不用贴图：
//   · 9 个圆形云团的并集（metaball 密度场）→ 圆润的积云轮廓
//   · 只用低频域扭曲让圆保持"圆"的同时略微不规则，避免锯齿碎边
//   · 云底沿水平线压平（积云平底）
//   · 亮白主体 + 底部淡蓝紫阴影带：受光量由"云内高度 + 梯度伪法线"合成，
//     交界随团块起伏，不再是"白边蓝芯"的贴片感
// 注意：与 Sky.hlsl 的云穹是两层——云穹负责天际线远景，本 Pass 负责有视差的近景云团。
// ─────────────────────────────────────────────────────────────
#include "common/SharedTypes.h"
#include "common/Noise.hlsl"

struct VSInput {
    float3 position : POSITION;
    float seed : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float opacity : TEXCOORD2;
    float fog : TEXCOORD3;
};

struct PSInput {
    float4 position : SV_Position;
    float seed : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float opacity : TEXCOORD2;
    float fog : TEXCOORD3;
};

PSInput VSMain(VSInput input) {
    PSInput o;
    o.position = mul(float4(input.position, 1.0f), gFrame.viewProj);
    o.seed = input.seed;
    o.uv = input.uv;
    o.opacity = input.opacity;
    o.fog = input.fog;
    return o;
}

// 云团"团块"布局（x, y, 半径）：q ∈ [-1,1]² 为 quad 局部坐标（quad 高宽比 0.56，
// 所以 q 空间的正圆在屏幕上是略扁的椭圆，正好是积云的比例）。
// 下方一排小团撑开云底宽度，上方几团堆出蓬松的圆顶。
static const float4 kPuffs[9] = {
    float4( 0.00f, -0.10f, 0.82f, 0.0f),   // 主体
    float4(-0.50f,  0.02f, 0.56f, 0.0f),   // 左肩
    float4( 0.50f,  0.00f, 0.54f, 0.0f),   // 右肩
    float4(-0.30f,  0.36f, 0.46f, 0.0f),   // 左上圆顶
    float4( 0.10f,  0.42f, 0.48f, 0.0f),   // 顶部主圆顶
    float4( 0.44f,  0.28f, 0.40f, 0.0f),   // 右上小圆顶
    float4(-0.60f,  0.22f, 0.34f, 0.0f),   // 左侧小鼓包
    float4( 0.72f, -0.14f, 0.30f, 0.0f),   // 右下边缘
    float4(-0.72f, -0.16f, 0.28f, 0.0f),   // 左下边缘
};

// 云团密度场：并集（平方衰减平滑叠加）。每个团块的位置/半径按 seed 轻微变化，
// 让每朵云长得不一样，但每个团块本身仍是圆，轮廓因此保持圆润。
float PuffField(float2 q, float seed) {
    float f = 0.0f;
    [unroll] for (int i = 0; i < 9; ++i) {
        float4 p = kPuffs[i];
        float a = Hash21(float2(seed * 3.7f + float(i) * 1.93f, 5.1f));
        float b = Hash21(float2(seed + float(i), 9.3f));
        float2 c = p.xy + float2((a - 0.5f) * 0.10f, (b - 0.5f) * 0.08f);
        float r = p.z * (0.86f + 0.28f * a);
        float2 d = (q - c) / r;
        float g = saturate(1.0f - dot(d, d));
        f += g * g;
    }
    return f;
}

float4 PSMain(PSInput input) : SV_Target {
    // 中心化：uv.v=0 在顶部 → q.y 向上为正
    const float2 q = float2(input.uv.x * 2.0f - 1.0f, 1.0f - input.uv.y * 2.0f);
    const float time = gFrame.cameraPosition.w;
    const float2 flow = float2(input.seed * 13.7f, input.seed * 7.1f) + float2(time * 0.010f, 0.0f);

    // 低频域扭曲（只用 2 个倍频）：给云体一点自然起伏，同时不破坏圆润轮廓
    const float wo = Fbm2(q * 1.15f + flow, 2) - 0.5f;
    const float wv = Fbm2(q * 1.15f + flow + float2(7.9f, 0.0f), 2) - 0.5f;
    const float2 qw = q + float2(wo * 0.14f, wv * 0.10f);

    // 密度 → 覆盖；用屏幕空间导数把轮廓过渡收窄到约 1 像素（边缘干净不毛糙）
    const float dens = PuffField(qw, input.seed);
    const float aa = max(fwidth(dens), 0.006f);
    const float body = smoothstep(0.36f - aa, 0.36f + aa, dens);
    const float baseCut = smoothstep(-0.50f, -0.36f, q.y);   // 云底压平（积云特征）
    const float border = 1.0f - smoothstep(0.94f, 1.0f, max(abs(q.x), abs(q.y)));  // 防 quad 裁切
    const float alpha = body * baseCut * border;
    if (alpha < 0.004f) discard;

    // 密度场梯度：反号即云团朝外的伪法线（x/y 分量）
    const float e = 0.06f;
    const float gradX = -(PuffField(qw + float2(e, 0.0f), input.seed) - PuffField(qw - float2(e, 0.0f), input.seed));
    const float gradY = -(PuffField(qw + float2(0.0f, e), input.seed) - PuffField(qw - float2(0.0f, e), input.seed));

    // 积云明暗：亮白主体 + 底部一条淡蓝紫阴影带。
    // 用"云内高度 + 朝上的鼓面"合成受光量：上部蓬松团全部受光，底缘和朝下的面落入阴影；
    // 交界随团块起伏自然弯曲。只靠伪法线的话云体内部会整片翻成背光，像一块蓝色贴片。
    const float litField = qw.y + 0.42f * gradY - 0.06f * gradX;
    const float lit = smoothstep(-0.20f, -0.06f, litField);
    const float3 cBot = float3(0.68f, 0.78f, 0.95f);    // 云底：淡蓝紫
    const float3 cMid = float3(0.88f, 0.925f, 0.985f);  // 过渡：微蓝的白
    const float3 cTop = float3(1.0f, 0.995f, 0.985f);   // 受光主体：亮白
    float3 col = lit < 0.5f ? lerp(cBot, cMid, lit * 2.0f) : lerp(cMid, cTop, lit * 2.0f - 1.0f);

    // 朝主光鼓起的团块略提亮并带一点暖阳色，保持体积感
    const float bulge = saturate(0.5f + 1.6f * (gradY * 0.72f - gradX * 0.28f));
    col *= 0.965f + 0.045f * bulge;
    col += gFrame.sunColor.rgb * smoothstep(0.55f, 0.95f, bulge) * 0.05f;

    // 距离雾：融进地平线，避免远处云团过"实"
    col = lerp(col, gFrame.skyHorizon.rgb, saturate(input.fog));

    return float4(saturate(col), saturate(alpha * input.opacity));
}
