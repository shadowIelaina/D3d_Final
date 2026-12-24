// HUD 着色器：屏幕空间像素坐标 → NDC 已在 CPU 完成，这里只做透传 + 图集 alpha 采样
// 顶点布局：POSITION(float2 NDC) / TEXCOORD(float2 uv) / COLOR(float4)

Texture2D<float> gFontAtlas : register(t0);
SamplerState gFontSampler : register(s0);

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

float4 PSMain(PSInput input) : SV_Target {
    float coverage = gFontAtlas.Sample(gFontSampler, input.uv);
    return float4(input.color.rgb, input.color.a * coverage);
}
