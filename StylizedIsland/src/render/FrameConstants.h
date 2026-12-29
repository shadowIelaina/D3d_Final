#pragma once
// 每帧常量的 C++ 镜像：字段顺序必须与 shaders/common/SharedTypes.h 完全一致。
// 全部使用 DirectXMath（随 Windows SDK 提供），矩阵按行主序存放，配合 HLSL 的 row_major。
#include <DirectXMath.h>

#include <cstddef>
#include <cstdint>

namespace si {

inline constexpr uint32_t kMaxCascades = 3;

struct alignas(16) PerFrameConstants {
    DirectX::XMFLOAT4X4 viewProj{};
    DirectX::XMFLOAT4X4 invViewProj{};
    DirectX::XMFLOAT4X4 lightViewProj[kMaxCascades]{};
    DirectX::XMFLOAT4 cameraPosition;   // xyz = 位置, w = 时间
    DirectX::XMFLOAT4 sunDirection;     // xyz = 指向太阳, w = 强度
    DirectX::XMFLOAT4 sunColor;         // rgb = 阳光色, a = 环境光强度
    DirectX::XMFLOAT4 skyTop;
    DirectX::XMFLOAT4 skyHorizon;
    DirectX::XMFLOAT4 shadowParams;
    DirectX::XMFLOAT4 cascadeSplits;
    DirectX::XMFLOAT4 fogParams;
    DirectX::XMFLOAT4 windParams;
    DirectX::XMFLOAT4 screenParams;
    DirectX::XMFLOAT4 ambientTint;
    DirectX::XMFLOAT4 waterFx;  // M4.5：xy = 小帆船世界 XZ, z = 泡沫环半径, w = 强度
    DirectX::XMFLOAT4 postParams;  // M5：x = Bloom 强度, y = 曝光, z = SSAO 强度, w = SSAO 世界半径
    DirectX::XMFLOAT4X4 prevViewProj{};  // M5b TAA：上一帧未抖动 viewProj（历史重投影用）
    DirectX::XMFLOAT4 taaParams;   // M5b：x = 历史权重, y = 上一帧历史可用, z/w = 当前抖动 NDC x/y
    DirectX::XMFLOAT4 taaParams2;  // M5b：x/y = 上一帧抖动 NDC x/y, z = TAA 开关, w = 保留
    // V-27：xyz = 第 0/1/2 级级联的「一个阴影纹素」对应的世界尺寸（米），w = 保留
    // 接收端法线偏移 / 深度 bias 全部按纹素世界尺寸等比推导，换 kSize 或改级联半径都自动跟随
    DirectX::XMFLOAT4 shadowParams2;
    // P1.5 H-06：主角逐帧顶点动画（HeroAnimPose）
    //   heroAnim0 = (A0, A1, fracA, B0)，heroAnim1 = (B1, fracB, 混合权重, 保留)
    DirectX::XMFLOAT4 heroAnim0;
    DirectX::XMFLOAT4 heroAnim1;
    // P4 V-28：石灯点光（克制，最多 1 盏）
    //   pointLightPosRadius = xyz 世界位置（灯室中心）, w 影响半径（米）
    //   pointLightColorIntensity = rgb 暖色, a 强度（0 = 关闭：未点亮石灯时整段着色器跳过）
    DirectX::XMFLOAT4 pointLightPosRadius;
    DirectX::XMFLOAT4 pointLightColorIntensity;
};

static_assert(offsetof(PerFrameConstants, invViewProj) == 64, "布局漂移");
static_assert(offsetof(PerFrameConstants, lightViewProj) == 128, "布局漂移");
static_assert(offsetof(PerFrameConstants, cameraPosition) == 320, "布局漂移");
static_assert(offsetof(PerFrameConstants, ambientTint) == 480, "布局漂移");
static_assert(offsetof(PerFrameConstants, waterFx) == 496, "布局漂移");
static_assert(offsetof(PerFrameConstants, postParams) == 512, "布局漂移");
static_assert(offsetof(PerFrameConstants, prevViewProj) == 528, "布局漂移");
static_assert(offsetof(PerFrameConstants, taaParams) == 592, "布局漂移");
static_assert(offsetof(PerFrameConstants, taaParams2) == 608, "布局漂移");
static_assert(offsetof(PerFrameConstants, shadowParams2) == 624, "布局漂移");
static_assert(offsetof(PerFrameConstants, heroAnim0) == 640, "布局漂移");
static_assert(offsetof(PerFrameConstants, heroAnim1) == 656, "布局漂移");
static_assert(offsetof(PerFrameConstants, pointLightPosRadius) == 672, "布局漂移");
static_assert(offsetof(PerFrameConstants, pointLightColorIntensity) == 688, "布局漂移");
static_assert(sizeof(PerFrameConstants) == 704, "布局漂移：需同步 shaders/common/SharedTypes.h");

}  // namespace si
