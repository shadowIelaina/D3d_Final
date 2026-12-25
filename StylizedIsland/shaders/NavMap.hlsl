// NavMap.hlsl — 路线 C 导航叠层专用像素着色器（只新增，不改 Hud.hlsl）
// 与 Hud.hlsl 共用同一套顶点布局：POSITION(float2 NDC) / TEXCOORD(float2 uv) / COLOR(float4)
//   PSMask  ：字体图集（R8）或纯色块 → 单通道覆盖度（行为与 Hud.hlsl 的 PSMain 一致）
//   PSChart ：海图底图（RGBA8：R=陆掩码 G=等深/等高线稿 B=高程 A=深浅/装饰）→ 羊皮纸海图配色
//   PSFog   ：迷雾掩码（R8：0=未探明 255=已探明）→ 顶点色作雾色，alpha = (1-掩码) * 顶点 alpha
// 采样器 s0 = LINEAR + CLAMP（与 NavOverlay 根签名一致）

Texture2D<float4> gTex : register(t0);
SamplerState gSamp : register(s0);

struct VSInput {
    float2 position : POSITION;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
};

struct PSInput {
    float4 position : SV_Position;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
};

PSInput VSMain(VSInput input) {
    PSInput output;
    output.position = float4(input.position, 0.0f, 1.0f);
    output.uv = input.uv;
    output.color = input.color;
    return output;
}

float4 PSMask(PSInput input) : SV_Target {
    float coverage = gTex.Sample(gSamp, input.uv).r;
    return float4(input.color.rgb, input.color.a * coverage);
}

float4 PSChart(PSInput input) : SV_Target {
    float4 m = gTex.Sample(gSamp, input.uv);
    float land = smoothstep(0.42, 0.58, m.r);
    float3 sea = lerp(float3(0.70, 0.86, 0.93), float3(0.46, 0.72, 0.89), saturate(m.a));
    float elev = saturate(m.b);
    float3 ground = lerp(float3(0.94, 0.90, 0.72), float3(0.64, 0.78, 0.49), smoothstep(0.06, 0.82, elev));
    ground *= 0.92 + 0.12 * elev;
    float3 col = lerp(sea, ground, land);
    col = lerp(col, float3(0.20, 0.30, 0.26), saturate(m.g) * 0.62);   // 等深 / 等高线稿
    return float4(col * input.color.rgb, input.color.a);
}

float4 PSFog(PSInput input) : SV_Target {
    float revealed = saturate(gTex.Sample(gSamp, input.uv).r);
    float a = (1.0 - revealed) * input.color.a;
    return float4(input.color.rgb, a);
}
