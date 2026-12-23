// 赛璐璐着色器起步版（成员 A 可直接复制到 Demos/IslandTycoon/Shaders/ 下扩展）
// 编译入口：
//   [-E ToonPS    -T ps_6_6]            -> 建筑/道具主着色
//   [-E OutlineVS -T vs_6_6]            -> 反向外壳描边顶点
//   [-E OutlinePS -T ps_6_6]            -> 反向外壳描边像素
// 与 Shaders/DefaultGeo.hlsl 的 VertexOut / DefaultPS.hlsl 的输入布局完全兼容，
// 复用现有 mGfxRootSignature，无需新增根签名。

#include "Shaders/Common.hlsl"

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
    float  ndl = dot(N, L);

    float shadow = 1.0f;
    if (gShadowsEnabled)
        shadow = CalcShadowFactor(pin.ShadowPosH);

    // 三档硬边光照；过渡宽度可由 PerObjectCB.gMiscFloat4.y 调节（默认 0.02）
    float hard = gMiscFloat4.y > 0.0f ? gMiscFloat4.y : 0.02f;
    float band = 0.0f;
    band += 0.35f * smoothstep(0.00f - hard, 0.00f + hard, ndl);
    band += 0.40f * smoothstep(0.45f - hard, 0.45f + hard, ndl);
    band += 0.25f * smoothstep(0.80f - hard, 0.80f + hard, ndl);
    band *= shadow;

    // 暗部偏冷、亮部偏暖，形成手绘色板感
    float3 shadowTint = float3(0.52f, 0.60f, 0.78f);
    float3 litTint    = float3(1.06f, 1.02f, 0.94f);
    float3 color = albedo.rgb * lerp(shadowTint, litTint, band);

    // 硬边卡通高光
    float3 H = normalize(L + normalize(gEyePosW - pin.PosW));
    float spec = step(0.92f, dot(N, H)) * (1.0f - matData.Roughness) * shadow;
    color += spec * 0.25f;

    // 阶梯雾，与卡通风格一致
    float dist = length(gEyePosW - pin.PosW);
    float fog = saturate((dist - gFogStart) / max(gFogRange, 1.0f));
    color = lerp(color, gFogColor.rgb, step(0.5f, fog) * 0.35f * gFogEnabled);

    return float4(color, albedo.a);
}

struct OutlineIn
{
    float3 PosL    : POSITION;
    float3 NormalL : NORMAL;
    float2 TexC    : TEXCOORD;
    float3 TangentU : TANGENT;
};

struct OutlineOut
{
    float4 PosH : SV_POSITION;
};

OutlineOut OutlineVS(OutlineIn vin
#if DRAW_INSTANCED
    , uint instanceID : SV_InstanceID
#endif
    )
{
    OutlineOut o = (OutlineOut)0;

#if DRAW_INSTANCED
    float4x4 world = gInstanceData[instanceID].World;
#else
    float4x4 world = gWorld;
#endif

    // 描边宽度通过 PerObjectCB.gMiscFloat4.x 传入（世界单位，默认 0.08）
    float width = gMiscFloat4.x > 0.0f ? gMiscFloat4.x : 0.08f;
    float3 posW = mul(float4(vin.PosL, 1.0f), world).xyz;
    float3 nrmW = normalize(mul(vin.NormalL, (float3x3)world));
    o.PosH = mul(float4(posW + nrmW * width, 1.0f), gViewProj);
    return o;
}

float4 OutlinePS(OutlineOut pin) : SV_Target
{
    return float4(0.08f, 0.10f, 0.15f, 1.0f);
}
