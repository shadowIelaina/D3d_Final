// ─────────────────────────────────────────────────────────────
// ShadowDepth.hlsl — CSM 阴影深度 Pass（只写深度，无像素着色器输出）
// 每个级联通过根常量传入一个 lightViewProj
// ─────────────────────────────────────────────────────────────
cbuffer CascadeConstants : register(b0) {
    row_major float4x4 gLightViewProj;
};

struct VSInput {
    float3 position : POSITION;
};

float4 VSMain(VSInput input) : SV_Position {
    return mul(float4(input.position, 1.0f), gLightViewProj);
}
