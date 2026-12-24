// A：赛璐璐着色器（成员 A 主责）——ToonPS / OutlineVS + OutlinePS / GhostPS。
// 编译入口（工作目录 = 仓库根 d3d12book_2ed-main，与 IslandWater.hlsl 一致）：
//   ToonPS    : [-E ToonPS    -T ps_6_6]（实例化变体追加 "-D DRAW_INSTANCED=1"）
//   OutlineVS : [-E OutlineVS -T vs_6_6]（实例化变体追加 "-D DRAW_INSTANCED=1"）
//   OutlinePS : [-E OutlinePS -T ps_6_6]
//   GhostPS   : [-E GhostPS   -T ps_6_6]
// VertexOut 与 Shaders/DefaultGeo.hlsl 完全一致，因此可直接搭配 standardVS /
// instancedStandardVS，复用现有 mGfxRootSignature，无需新增根签名。
// 可调参数走 PerObjectCB：gMiscFloat4.x = 描边宽度（世界单位），gMiscFloat4.y = 明暗过渡宽度。

#include "Shaders/Common.hlsl"
#include "Demos/IslandTycoon/Shaders/ToonUtils.hlsl"

struct VertexOut
{
    float4 PosH       : SV_POSITION;
    float4 ShadowPosH : POSITION0;
    float4 SsaoPosH   : POSITION1;
    float3 PosW       : POSITION2;
    float3 NormalW    : NORMAL;
    float3 TangentW   : TANGENT;
    float2 TexC       : TEXCOORD;

#if DRAW_INSTANCED
    nointerpolation uint MatIndex : MATINDEX;
    nointerpolation uint CubeMapIndex : CUBEMAP_INDEX;
#endif
};

float4 ToonPS(VertexOut pin) : SV_Target
{
#if DRAW_INSTANCED
    MaterialData matData = gMaterialData[pin.MatIndex];
#else
    MaterialData matData = gMaterialData[gMaterialIndex];
#endif

    float4 albedo = matData.DiffuseAlbedo;
    Texture2D diffuseMap = ResourceDescriptorHeap[matData.DiffuseMapIndex];
    albedo *= diffuseMap.Sample(GetAnisoWrapSampler(), pin.TexC);

#ifdef ALPHA_TEST
    clip(albedo.a - 0.1f);
#endif

    float3 N = normalize(pin.NormalW);
    float3 L = -normalize(gLights[0].Direction);
    float ndl = dot(N, L);

#if DRAW_INSTANCED
    // 实例化路径不绑定 PerObjectCB，过渡宽度用固定值
    float hard = 0.03f;
#else
    float hard = gMiscFloat4.y > 0.0f ? gMiscFloat4.y : 0.03f;
#endif

    float band = ToonLightBand(ndl, hard);

    // 硬阴影：暗部整体压一档，但保留材质颜色
    float shadow = 1.0f;
    if (gShadowsEnabled)
        shadow = ToonHardShadowFactor(pin.ShadowPosH);
    band *= lerp(0.55f, 1.0f, shadow);

    // 暗部偏冷、亮部偏暖，形成手绘色板
    float3 shadowTint = float3(0.52f, 0.60f, 0.78f);
    float3 litTint    = float3(1.06f, 1.02f, 0.94f);
    float3 color = albedo.rgb * lerp(shadowTint, litTint, saturate(band));

    // 硬边卡通高光（不与阴影叠加）
    float3 V = normalize(gEyePosW - pin.PosW);
    float3 H = normalize(L + V);
    float specMask = step(0.93f, dot(N, H));
    color += specMask * (1.0f - saturate(matData.Roughness)) * 0.35f * shadow;

    // 阶梯雾
    color = ToonStepFog(color, pin.PosW);

    return float4(color, albedo.a);
}

//-----------------------------------------------------------------------------
// 反向外壳描边：顶点沿世界法线外扩，PSO 设 CullMode = FRONT（只画背面壳）
//-----------------------------------------------------------------------------
struct OutlineVertexIn
{
    float3 PosL     : POSITION;
    float3 NormalL  : NORMAL;
    float2 TexC     : TEXCOORD;
    float3 TangentU : TANGENT;
};

struct OutlineVertexOut
{
    float4 PosH : SV_POSITION;
};

OutlineVertexOut OutlineVS(OutlineVertexIn vin
#if DRAW_INSTANCED
    , uint instanceID : SV_InstanceID
#endif
    )
{
    OutlineVertexOut o = (OutlineVertexOut)0;

#if DRAW_INSTANCED
    float4x4 world = gInstanceData[instanceID].World;
    float width = 0.10f;   // 实例化路径无 PerObjectCB，用固定宽度
#else
    float4x4 world = gWorld;
    float width = gMiscFloat4.x > 0.0f ? gMiscFloat4.x : 0.10f;
#endif

    float3 posW = mul(float4(vin.PosL, 1.0f), world).xyz;
    float3 nrmW = normalize(mul(vin.NormalL, (float3x3)world));
    o.PosH = mul(float4(posW + nrmW * width, 1.0f), gViewProj);
    return o;
}

float4 OutlinePS(OutlineVertexOut pin) : SV_Target
{
    return float4(0.07f, 0.09f, 0.14f, 1.0f);
}

//-----------------------------------------------------------------------------
// 建造幽灵预览（成员 C 使用）：gMiscUint4.x = 0 材质色 / 1 合法(绿) / 2 非法(红)
// 半透明度取 gMiscFloat4.w；为 0 时用材质 alpha。
//-----------------------------------------------------------------------------
float4 GhostPS(VertexOut pin) : SV_Target
{
    MaterialData matData = gMaterialData[gMaterialIndex];

    float4 albedo = matData.DiffuseAlbedo;
    Texture2D diffuseMap = ResourceDescriptorHeap[matData.DiffuseMapIndex];
    albedo *= diffuseMap.Sample(GetAnisoWrapSampler(), pin.TexC);

    float3 tint = albedo.rgb;
    if (gMiscUint4.x == 1)
        tint = float3(0.25f, 0.95f, 0.35f);
    else if (gMiscUint4.x == 2)
        tint = float3(1.00f, 0.30f, 0.25f);

    // 保留一点卡通明暗，避免预览一片死平
    float ndl = saturate(dot(normalize(pin.NormalW), -normalize(gLights[0].Direction)));
    tint *= lerp(0.65f, 1.05f, ToonLightBand(ndl, 0.05f));

    float alpha = gMiscFloat4.w > 0.0f ? gMiscFloat4.w : max(albedo.a, 0.45f) * 0.6f;
    return float4(tint, alpha);
}
