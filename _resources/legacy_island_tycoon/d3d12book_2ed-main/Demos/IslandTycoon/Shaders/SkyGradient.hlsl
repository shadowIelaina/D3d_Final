// A：渐变天空（赛璐璐模式）。不改共享 Shaders/Sky.hlsl，另建工程内版本。
// 颜色随 PerPassCB 联动：地平线取 gFogColor，天顶为冷蓝，并叠加主光方向的太阳光晕，
// 后续 D 做昼夜循环时只需改 gFogColor / gLights[0].Direction 即可同步变化。
// 编译入口：[-E VS -T vs_6_6] / [-E PS -T ps_6_6]

#include "Shaders/Common.hlsl"

struct VertexIn
{
    float3 PosL    : POSITION;
    float3 NormalL : NORMAL;
    float2 TexC    : TEXCOORD;
};

struct VertexOut
{
    float4 PosH : SV_POSITION;
    float3 PosL : POSITION;
};

VertexOut VS(VertexIn vin)
{
    VertexOut vout;

    // 用局部顶点位置作为渐变方向
    vout.PosL = vin.PosL;

    float4 posW = mul(float4(vin.PosL, 1.0f), gWorld);

    // 天空球始终以相机为中心
    posW.xyz += gEyePosW;

    // z = w，使天空球永远位于远平面
    vout.PosH = mul(posW, gViewProj).xyww;

    return vout;
}

float4 PS(VertexOut pin) : SV_Target
{
    float3 v = normalize(pin.PosL);

    float horizon = saturate(v.y);
    float3 zenith = float3(0.28f, 0.50f, 0.85f);
    float3 skyColor = lerp(gFogColor.rgb, zenith, pow(horizon, 0.45f));

    // 太阳方向淡光晕
    float sunAmt = pow(saturate(dot(v, -normalize(gLights[0].Direction))), 8.0f);
    skyColor += sunAmt * float3(0.35f, 0.28f, 0.18f);

    return float4(skyColor, 1.0f);
}
