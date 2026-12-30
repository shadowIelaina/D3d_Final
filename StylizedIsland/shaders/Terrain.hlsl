// ─────────────────────────────────────────────────────────────
// Terrain.hlsl — 地形 BasePass
//   splat(R=岩 R/G=沙/B=草/A=水下礁沙) 已归一化，直接按权重混合基色
//   叠加：高度渐变（草低深高黄绿）、低频斑点、顶点色 AO/色相抖动
//   M5b：两层程序化细节法线（微起伏，按 splat 权重/像素足迹淡出）
//   光照：Cel 色阶 + 风格化高光 + 暖 Rim + CSM 阴影 + 距离雾
// ─────────────────────────────────────────────────────────────
#include "common/SharedTypes.h"
#include "common/Noise.hlsl"
#include "common/StylizedLighting.hlsl"

Texture2D<float4> gSplat : register(t0);
Texture2D<float4> gRamp : register(t1);

SamplerState gLinearWrap : register(s0);
SamplerState gPointClamp : register(s3);

struct VSInput {
    float3 position : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

struct PSInput {
    float4 position : SV_Position;
    float3 worldPos : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float4 color : TEXCOORD3;
};

PSInput VSMain(VSInput input) {
    PSInput o;
    o.position = mul(float4(input.position, 1.0f), gFrame.viewProj);
    o.worldPos = input.position;
    o.normal = input.normal;
    o.uv = input.uv;
    o.color = input.color;
    return o;
}

float4 PSMain(PSInput input) : SV_Target {
    float3 N = normalize(input.normal);
    float3 V = normalize(gFrame.cameraPosition.xyz - input.worldPos);

    // ── splat 权重（CPU 侧已归一化，这里再做一次防御性归一化） ──
    float4 splat = gSplat.Sample(gLinearWrap, input.uv);
    splat /= max(dot(splat, float4(1.0f, 1.0f, 1.0f, 1.0f)), 1e-4f);

    const float h = input.worldPos.y;
    // 低频世界坐标噪声：打破平涂，同时不产生颗粒
    float mott = Fbm2(input.worldPos.xz * 0.09f, 3);
    float mottBig = Fbm2(input.worldPos.xz * 0.022f, 3);

    // 草：低处深翠绿，高处偏黄绿（原神草地那种明快渐变）
    // V-43：高处色（0.68,0.86,0.28）在正午太阳 1.0 + Cel 最亮档 0.92 下 albedo 就已接近 0.88 显示值，
    //       山顶草坡整片晒成奶油白。保留「越高越黄绿」的走向，只把亮度和黄味各收一档。
    float3 grass = lerp(float3(0.22f, 0.58f, 0.22f), float3(0.46f, 0.60f, 0.21f), saturate((h - 2.0f) / 24.0f));
    grass = lerp(grass, float3(0.54f, 0.62f, 0.28f), mottBig * 0.22f);
    grass *= 0.96f + 0.08f * mott;

    // 沙滩：暖米白，靠近水线更亮（饱和度略高，落在阴影阶里也还是沙色而不是灰泥）
    // V-43：0.99 的 R 通道在直射下直接顶到 ACES 白点，收一档后仍是亮米白，但能留住沙粒明暗
    float3 sand = lerp(float3(0.86f, 0.76f, 0.55f), float3(0.76f, 0.64f, 0.42f), mott * 0.55f);

    // 岩崖：暖浅灰，朝上的面更亮（旧版冷灰紫偏暗，山顶会糊成一块暗斑）
    // V-43：顶面 albedo 由 0.76 收到 0.46（原值 × 太阳 1.0 + Cel 最亮档 0.92 + 环境光 ≈1.0，
    //       正午山顶裸岩整片压到 ACES 白点，只剩轮廓没有起伏）；底面色同步收一档保持梯度
    float3 rock = lerp(float3(0.34f, 0.33f, 0.34f), float3(0.46f, 0.44f, 0.41f), saturate(N.y * 1.7f));
    rock *= 0.90f + 0.20f * mott;

    // 水下礁沙：浅处暖沙，深处透出青绿（M3 会被真实海水覆盖）
    float3 seabed = lerp(float3(0.80f, 0.73f, 0.55f), float3(0.09f, 0.40f, 0.60f), saturate(-h / 9.0f));

    float3 albedo = grass * splat.b + sand * splat.g + rock * splat.r + seabed * splat.a;

    // 顶点色：rgb = 明度/色相抖动，a = 凹处 AO
    albedo *= input.color.rgb;
    albedo *= lerp(0.70f, 1.0f, saturate(input.color.a));

    // ── M2 浅水焦散：只作用于水下海床（h<0），两层噪声错位得到网状亮纹 ──
    // 越浅越亮（随水深衰减）；水面半透明覆盖后能透出来
    const float underwater = saturate(-h / 1.5f) * splat.a;
    if (underwater > 0.001f) {
        const float time = gFrame.cameraPosition.w;
        const float2 cp = input.worldPos.xz * 0.16f;
        const float a = Fbm2(cp + float2(time * 0.07f, time * 0.03f), 2);
        const float b = Fbm2(cp * 1.15f + float2(11.3f - time * 0.05f, 4.7f + time * 0.06f), 2);
        const float ridge = 1.0f - saturate(abs(a - b) * 3.2f);
        const float caustic = pow(ridge, 3.0f) * underwater * saturate(1.0f + h * 0.22f);
        albedo += float3(0.55f, 0.78f, 0.62f) * caustic * 0.55f;
    }

    float roughness = saturate(splat.r * 0.55f + splat.g * 0.92f + splat.b * 0.80f + splat.a * 0.95f);
    // V-43：地形是粗糙表面，不给「镜面高光块」——原来裸岩 roughness≈0.55 时，正午俯视机位下
    //   地面法线与太阳/视线几乎构成镜面反射几何，N·H≈1 在整片平地上都成立（实测高光项 ≈0.30，
    //   与直射项 0.45 同量级），整片山顶被加白、再被 ACES 压成白纸，只剩细节法线切出的亮条纹。
    //   抬到 0.95 后高光幅度只剩 ~4%，保留一点点干沙/岩面的"反光感"但不改变固有色明度。
    roughness = max(roughness, 0.95f);
    float rimScale = saturate(splat.b * 1.15f + splat.g * 0.45f + splat.r * 0.55f);

    // ── M5b 地形细节法线：两层程序化微起伏（λ≈0.55 m 细粒 + λ≈2.3 m 中尺度）的梯度 → 扰动表面法线 ──
    // 梯度幅值只取 0.07~0.09（等效坡度约 5°）：上一版把梯度直接当 1~2 的坡度用，Cel 色阶边界与
    // 风格化高光被切成细长亮纹，近景读成"水面流纹 / 拉丝"而不是地表。按 splat 权重分配
    // （草 1.0 / 岩 0.85 / 沙 0.35 / 水下 0.10），按像素足迹淡出（细粒 0.10~0.30 m、中尺度 0.45~1.2 m；
    // 默认 400 m 机位足迹约 0.36 m 只剩中尺度、且很淡），再投到切平面（只改朝向、不压平坡度）
    {
        const float2 dpxz = input.worldPos.xz;
        const float foot = max(fwidth(dpxz.x), fwidth(dpxz.y));
        const float wFine = 1.0f - smoothstep(0.10f, 0.30f, foot);
        const float wMid = 1.0f - smoothstep(0.45f, 1.20f, foot);
        if (wFine > 0.001f || wMid > 0.001f) {
            const float e = 0.06f;   // 噪声域差分步长：ΔF/e ≈ ∇F（无量纲），乘幅值即坡度
            float2 grad = float2(0.0f, 0.0f);
            if (wFine > 0.001f) {
                const float2 q = dpxz * 1.82f;   // λ≈0.55 m
                const float m = Fbm2(q, 2);
                grad += float2(Fbm2(q + float2(e, 0.0f), 2) - m, Fbm2(q + float2(0.0f, e), 2) - m)
                        * (0.085f * wFine / e);
            }
            if (wMid > 0.001f) {
                const float2 q = dpxz * 0.44f;   // λ≈2.3 m
                const float m = Fbm2(q, 2);
                grad += float2(Fbm2(q + float2(e, 0.0f), 2) - m, Fbm2(q + float2(0.0f, e), 2) - m)
                        * (0.070f * wMid / e);
            }
            const float wSplat = saturate(splat.b * 1.00f + splat.r * 0.85f + splat.g * 0.35f + splat.a * 0.10f);
            grad *= wSplat;
            float3 bump = float3(-grad.x, 0.0f, -grad.y);
            bump -= N * dot(bump, N);
            N = normalize(N + bump);
        }
    }

    float shadow = SampleShadow(input.worldPos, N, input.position.xy);
    // 沙滩朝相机的缓坡在逆光时半兰伯特偏低，会整片掉进暗阶被冷色环境光拉成灰泥；
    // 用 celBias 把沙地的色阶抬回中间档（只在有沙权重的地方生效，岩石/草不受影响）
    const float celBias = splat.g * 0.22f;
    float3 color =
        StylizedShade(albedo, N, V, input.worldPos, shadow, roughness, rimScale, gRamp, gPointClamp, celBias);
    color = ApplyFog(color, input.worldPos);

    return float4(color, 1.0f);
}
