// ─────────────────────────────────────────────────────────────
// ShadowDepth.hlsl — CSM 阴影深度 Pass（只写深度，无像素着色器输出）
// 每个级联通过根常量传入一个 lightViewProj
//   · VSMain           地形（单网格）
//   · VSMainInstanced  M3 植被（树/灌木/岩石实例，只做 Y 轴旋转 + 缩放，不摆风）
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

struct VSInstancedInput {
    float3 position : POSITION;
    float3 instPos : INSTPOS;
    float instYaw : INSTYAW;
    float instScale : INSTSCALE;
};

float4 VSMainInstanced(VSInstancedInput input) : SV_Position {
    const float cy = cos(input.instYaw);
    const float sy = sin(input.instYaw);
    const float3 lp = input.position * input.instScale;
    const float3 wp = float3(lp.x * cy + lp.z * sy, lp.y, -lp.x * sy + lp.z * cy) + input.instPos;
    return mul(float4(wp, 1.0f), gLightViewProj);
}
