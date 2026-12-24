// ─────────────────────────────────────────────────────────────
// CloudBillboard.hlsl — M2 视差云团（相机朝向 quad，每朵 2 三角形）
// 造型与体积感全部在片元里生成，不用贴图：
//   · 9 个圆形云团的并集（metaball 密度场）→ 圆润的积云轮廓
//   · 只用低频域扭曲让圆保持"圆"的同时略微不规则，避免锯齿碎边
//   · 云底沿水平线压平（积云平底）
//   · 由密度场梯度求伪法线，按固定上方光源切两阶 Cel：白亮顶 / 淡蓝紫底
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

    // 密度 → 覆盖；云底压平；quad 四边强制淡出，避免被矩形裁出直边
    const float dens = PuffField(qw, input.seed);
    const float body = smoothstep(0.34f, 0.44f, dens);
    const float baseCut = smoothstep(-0.50f, -0.36f, q.y);
    const float border = 1.0f - smoothstep(0.94f, 1.0f, max(abs(q.x), abs(q.y)));
    const float alpha = body * baseCut * border;
    if (alpha < 0.004f) discard;

    // 伪法线：密度场梯度指向云体内部，取反得到朝外的圆润法线（z 分量控制体积感）
    const float e = 0.06f;
    const float gx = PuffField(qw + float2(e, 0.0f), input.seed) - PuffField(qw - float2(e, 0.0f), input.seed);
    const float gy = PuffField(qw + float2(0.0f, e), input.seed) - PuffField(qw - float2(0.0f, e), input.seed);
    const float3 N = normalize(float3(-gx, -gy, 0.11f));
    float3 L = normalize(float3(-0.28f, 0.72f, 0.46f));  // 上方偏左的固定主光

    // 两阶 Cel：受光面亮白，背光面淡蓝紫；用窄 smoothstep 保持干净的块面交界
    const float ndl = dot(N, L);
    const float lit = smoothstep(0.40f, 0.52f, ndl);
    const float3 cBot = float3(0.70f, 0.79f, 0.95f);
    const float3 cTop = float3(1.0f, 0.995f, 0.985f);
    float3 col = lerp(cBot, cTop, lit);
    col *= 0.94f + 0.06f * saturate(q.y * 1.2f + 0.5f);  // 云底略压冷

    // 受光最亮处一点暖阳色
    col += gFrame.sunColor.rgb * smoothstep(0.75f, 0.95f, saturate(ndl)) * 0.07f;

    // 距离雾：融进地平线，避免远处云团过"实"
    col = lerp(col, gFrame.skyHorizon.rgb, saturate(input.fog));

    return float4(saturate(col), saturate(alpha * input.opacity));
}
