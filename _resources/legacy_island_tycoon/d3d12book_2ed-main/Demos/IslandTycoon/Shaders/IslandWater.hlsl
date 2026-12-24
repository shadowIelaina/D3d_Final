// B4：海岛卡通水面。编译路径（相对仓库根目录工作目录）：
//   Demos\IslandTycoon\Shaders\IslandWater.hlsl  [-E VS -T vs_6_6] / [-E PS -T ps_6_6]
// 复用现有 mGfxRootSignature 与 PerPassCB，无需新增常量缓冲。

#include "Shaders/Common.hlsl"

struct VertexIn
{
    float3 PosL    : POSITION;
    float3 NormalL : NORMAL;
    float2 TexC    : TEXCOORD;
    float3 TangentU : TANGENT;
};

struct VertexOut
{
    float4 PosH       : SV_POSITION;
    float3 PosW       : POSITION0;
    float3 NormalW    : NORMAL;
    float2 TexC       : TEXCOORD;
    float4 ShadowPosH : POSITION1;
};

VertexOut VS(VertexIn vin)
{
    VertexOut o = (VertexOut)0;
    float4 posW = mul(float4(vin.PosL, 1.0f), gWorld);
    o.PosW = posW.xyz;
    o.NormalW = mul(vin.NormalL, (float3x3)gWorld);
    o.PosH = mul(posW, gViewProj);
    o.TexC = mul(float4(vin.TexC, 0.0f, 1.0f), gTexTransform).xy;
    o.ShadowPosH = mul(posW, gShadowTransform);
    return o;
}

float4 PS(VertexOut pin) : SV_Target
{
    MaterialData matData = gMaterialData[gMaterialIndex];
    Texture2D waterMap = ResourceDescriptorHeap[matData.DiffuseMapIndex];

    float2 uv0 = pin.TexC * 24.0f + float2(gTotalTime * 0.015f, gTotalTime * 0.010f);
    float2 uv1 = pin.TexC * 37.0f + float2(-gTotalTime * 0.012f, gTotalTime * 0.018f);
    float wave = 0.5f * (
        waterMap.Sample(GetLinearWrapSampler(), uv0).r +
        waterMap.Sample(GetLinearWrapSampler(), uv1).r);

    // 卡通两档蓝色 + 白色浪花条纹
    float lightBand = smoothstep(0.50f, 0.55f, wave);
    float foam = smoothstep(0.80f, 0.86f, wave);
    float3 deep = float3(0.12f, 0.42f, 0.70f);
    float3 shallow = float3(0.26f, 0.68f, 0.88f);
    float3 color = lerp(deep, shallow, lightBand);
    color = lerp(color, float3(0.92f, 0.97f, 1.0f), foam * 0.75f);
    color *= matData.DiffuseAlbedo.rgb * 1.6f;

    float3 toEye = normalize(gEyePosW - pin.PosW);
    float fresnel = pow(1.0f - saturate(dot(normalize(pin.NormalW), toEye)), 3.0f);
    color = lerp(color, float3(0.75f, 0.90f, 0.98f), fresnel * 0.35f);

    return float4(color, matData.DiffuseAlbedo.a);
}
