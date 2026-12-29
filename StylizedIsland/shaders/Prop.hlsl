// ─────────────────────────────────────────────────────────────
// Prop.hlsl — M4 道具与地标（鸟居 / 石灯 / 水井 / 长椅 / 樱花 / 木桥 / 小帆船 …）
//   · 顶点：烘焙好的道具网格（槽 0：位置/法线/颜色(albedo + Ramp 行)/extra(粗糙度, 自发光)）
//           + 每实例数据（槽 1：位置/朝向/缩放/随波/风摆/明度/描边宽度）
//   · 光照：统一 StylizedLighting.hlsl 的 StylizedShade（Ramp 行 0 = Cel 三阶），
//           法线统一朝观察者翻转，兼容帆/布/纸罩这类双面薄片
//   · 小帆船（instBob>0）：升沉 + 横摇 + 纵摇 的随波起伏
//   · 樱花/竹/芦苇（instSway>0）：按局部高度做梢部风摆（与植被同一套风场相位）
//   · 描边：VSOutline 沿法线外扩的 inverted-hull（PSOutline 输出墨色，带距离雾）
//   · 接触阴影：VSContact/PSContact 画贴地 3×3 暗斑（alpha 混合）
// ─────────────────────────────────────────────────────────────
#include "common/SharedTypes.h"
#include "common/Noise.hlsl"
#include "common/StylizedLighting.hlsl"
#include "common/HeroAnim.hlsl"

Texture2D<float4> gRamp : register(t1);
SamplerState gPointClamp : register(s3);

struct VSInput {
    float3 position : POSITION;
    float3 normal : NORMAL;
    float4 color : COLOR0;
    float2 extra : TEXCOORD0;
    float3 instPos : INSTPOS;
    float instYaw : INSTYAW;
    float instScale : INSTSCALE;
    float instBob : INSTBOB;
    float instSway : INSTSWAY;
    float instTint : INSTTINT;
    float instOutline : INSTOUTLINE;
};

// P1.5 H-04：主角专用顶点输入——字段与 VSInput 完全一致，只多一个 SV_VertexID（不进输入布局）。
// 单独一套入口而不是在 VSInput 里加标记，是因为 CollectiblePass 也复用 VSMain/VSOutline，
// 改共享签名会让它的输入布局/根签名对不上（CreateGraphicsPipelineState E_INVALIDARG）。
struct HeroVSInput {
    float3 position : POSITION;
    float3 normal : NORMAL;
    float4 color : COLOR0;
    float2 extra : TEXCOORD0;
    float3 instPos : INSTPOS;
    float instYaw : INSTYAW;
    float instScale : INSTSCALE;
    float instBob : INSTBOB;
    float instSway : INSTSWAY;
    float instTint : INSTTINT;
    float instOutline : INSTOUTLINE;
    uint vid : SV_VertexID;
};

struct PSInput {
    float4 position : SV_Position;
    float3 worldPos : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float4 color : TEXCOORD2;
    float2 extra : TEXCOORD3;
    nointerpolation float tint : TEXCOORD4;
};

// 局部空间变形（已乘 instScale）：船随波 + 梢部风摆。主体与描边壳共用，保证外扩壳跟着动、不错位
// 参数摊平成标量：VSInput 与 HeroVSInput 两套结构都能调（HLSL 没有函数模板）
float3 PropLocalMotion(float3 lp, float bob, float sway, float yaw, float scale, float2 instPos) {
    const float t = gFrame.windParams.z;

    // ── 船：升沉 + 横摇 + 纵摇（绕局部 X/Z 的小角度旋转） ──
    if (bob > 0.001f) {
        const float phase = instPos.x * 0.13f + instPos.y * 0.17f;
        const float heave = sin(t * 1.15f + phase) * 0.055f * bob;
        const float roll = sin(t * 0.95f + phase * 1.7f) * 0.040f * bob;
        const float pitch = sin(t * 1.35f + phase * 0.6f) * 0.026f * bob;
        float3 q = lp;
        const float y1 = q.y * cos(roll) - q.z * sin(roll);
        const float z1 = q.y * sin(roll) + q.z * cos(roll);
        q.y = y1;
        q.z = z1;
        const float x2 = q.x * cos(pitch) + q.y * sin(pitch);
        const float y2 = -q.x * sin(pitch) + q.y * cos(pitch);
        q.x = x2;
        q.y = y2 + heave;
        lp = q;
    }

    // ── 风摆：局部高度 1.1m 以上开始弯，梢部摆幅 = sway * scale ──
    if (sway > 1e-4f) {
        float bend = saturate((lp.y - 1.1f) * 0.30f);
        bend *= bend;
        if (bend > 1e-4f) {
            const float strength = gFrame.windParams.x;
            const float freq = gFrame.windParams.y;
            const float2 wdir = float2(0.86f, 0.50f);
            const float2 wperp = float2(-0.50f, 0.86f);
            const float2 p = instPos;
            const float phase = instPos.x * 0.31f + instPos.y * 0.27f;
            const float wave = sin(t * 2.2f * freq + phase + dot(p, wdir) * 0.30f) * 0.65f +
                               sin(t * 3.7f * freq + phase * 1.7f + dot(p, wperp) * 0.45f) * 0.35f;
            const float gust = 0.60f + 0.40f * sin(t * 0.55f * freq + dot(p, wdir) * 0.045f);
            const float flutter = sin(t * 5.3f * freq + phase * 2.3f + dot(p, wperp) * 1.10f) * 0.22f;
            const float gain = sway * scale * bend * (strength / 0.6f);
            lp.xz += wdir * (wave * gust * gain) + wperp * (flutter * gain);
        }
    }
    return lp;
}

float3 PropLocalMotion(VSInput input, float3 lp) {
    return PropLocalMotion(lp, input.instBob, input.instSway, input.instYaw, input.instScale,
                           float2(input.instPos.x, input.instPos.z));
}

float3 PropLocalMotion(HeroVSInput input, float3 lp) {
    return PropLocalMotion(lp, input.instBob, input.instSway, input.instYaw, input.instScale,
                           float2(input.instPos.x, input.instPos.z));
}

float3 PropRotateY(float3 lp, float yaw) {
    const float cy = cos(yaw);
    const float sy = sin(yaw);
    return float3(lp.x * cy + lp.z * sy, lp.y, -lp.x * sy + lp.z * cy);
}

PSInput VSMain(VSInput input) {
    const float3 lp = PropLocalMotion(input, input.position * input.instScale);
    const float3 wp = PropRotateY(lp, input.instYaw) + input.instPos;
    const float3 n = PropRotateY(input.normal, input.instYaw);

    PSInput o;
    o.position = mul(float4(wp, 1.0f), gFrame.viewProj);
    o.worldPos = wp;
    o.normal = n;
    o.color = input.color;
    o.extra = input.extra;
    o.tint = input.instTint;
    return o;
}

// ── P1.5 H-04：主角入口——位置/法线改从逐帧动画表查表（主角不随波、不摆风） ──
PSInput VSMainHero(HeroVSInput input) {
    const HeroPose hp = SampleHeroPose(input.vid, gFrame.heroAnim0, gFrame.heroAnim1);
    const float3 lp = PropLocalMotion(input, hp.pos * input.instScale);
    const float3 wp = PropRotateY(lp, input.instYaw) + input.instPos;

    PSInput o;
    o.position = mul(float4(wp, 1.0f), gFrame.viewProj);
    o.worldPos = wp;
    o.normal = PropRotateY(hp.nrm, input.instYaw);
    o.color = input.color;
    o.extra = input.extra;
    o.tint = input.instTint;
    return o;
}

float4 PSMain(PSInput input) : SV_Target {
    float3 N = normalize(input.normal);
    const float3 V = normalize(gFrame.cameraPosition.xyz - input.worldPos);
    // 双面薄片（帆/布/纸罩）与绕序不敏感：法线统一朝观察者
    if (dot(N, V) < 0.0f) N = -N;

    float3 albedo = input.color.rgb * lerp(0.95f, 1.04f, input.tint);
    const float shadow = SampleShadow(input.worldPos, N, input.position.xy);
    const float roughness = input.extra.x;
    // 自发光（石灯纸罩、神社纸窗）：暖色补光，阴影里也亮一点
    const float emissive = input.extra.y;
    // V-28：自发光网格不吃石灯补光（灯罩自身已经过 bloom 阈值，再叠会整片过曝）
    const float pointFill = (emissive > 0.001f) ? 0.0f : 1.0f;
    float3 color = StylizedShade(albedo, N, V, input.worldPos, shadow, roughness, 0.32f, gRamp, gPointClamp,
                                 0.0f, pointFill);

    if (emissive > 0.001f) {
        color += albedo * float3(1.0f, 0.88f, 0.62f) * (emissive * 0.42f) * (0.65f + 0.35f * shadow);
    }

    color = ApplyFog(color, input.worldPos);
    return float4(color, 1.0f);
}

// ── 描边：沿法线外扩的背面壳（inverted hull，PSO 用 CULL_FRONT） ──
struct OutlinePSIn {
    float4 position : SV_Position;
    float3 worldPos : TEXCOORD0;
};

OutlinePSIn VSOutline(VSInput input) {
    const float width = 0.022f * input.instOutline;
    const float3 lp = PropLocalMotion(input, (input.position + input.normal * width) * input.instScale);
    const float3 wp = PropRotateY(lp, input.instYaw) + input.instPos;

    OutlinePSIn o;
    o.position = mul(float4(wp, 1.0f), gFrame.viewProj);
    o.worldPos = wp;
    return o;
}

// P1.5 H-04：主角描边——用烘焙好的逐帧平滑法线外扩，inverted-hull 不会在重合顶点处裂开
OutlinePSIn VSOutlineHero(HeroVSInput input) {
    const float width = 0.022f * input.instOutline;
    const HeroPose hp = SampleHeroPose(input.vid, gFrame.heroAnim0, gFrame.heroAnim1);
    const float3 lp = PropLocalMotion(input, (hp.pos + hp.snrm * width) * input.instScale);
    const float3 wp = PropRotateY(lp, input.instYaw) + input.instPos;

    OutlinePSIn o;
    o.position = mul(float4(wp, 1.0f), gFrame.viewProj);
    o.worldPos = wp;
    return o;
}

float4 PSOutline(OutlinePSIn input) : SV_Target {
    const float3 ink = float3(0.10f, 0.09f, 0.13f);
    return float4(ApplyFog(ink, input.worldPos), 1.0f);
}

// ── 接触阴影：贴地暗斑（3×3 网格，uv ∈ [-1,1]，径向衰减） ──
struct ContactVSIn {
    float3 position : POSITION;
    float2 uv : TEXCOORD0;
    float strength : TEXCOORD1;
};

struct ContactPSIn {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float strength : TEXCOORD1;
};

ContactPSIn VSContact(ContactVSIn input) {
    ContactPSIn o;
    o.position = mul(float4(input.position, 1.0f), gFrame.viewProj);
    o.uv = input.uv;
    o.strength = input.strength;
    return o;
}

float4 PSContact(ContactPSIn input) : SV_Target {
    const float d = length(input.uv);
    float a = saturate(1.0f - d);
    a = a * a * (3.0f - 2.0f * a);
    a *= input.strength;
    if (a < 0.004f) discard;
    return float4(0.09f, 0.10f, 0.17f, a);
}
