// ─────────────────────────────────────────────────────────────
// SharedTypes.h — 每帧常量（C++ 侧镜像见 src/render/FrameConstants.h）
// 约定：矩阵一律 row_major，配合 mul(rowVector, matrix)；
//       C++ 侧 static_assert 校验总大小，改动后必须同步。
// ─────────────────────────────────────────────────────────────
#ifndef SI_SHARED_TYPES_H
#define SI_SHARED_TYPES_H

#define SI_MAX_CASCADES 3

struct PerFrameConstants {
    row_major float4x4 viewProj;                       // 0
    row_major float4x4 invViewProj;                    // 64
    row_major float4x4 lightViewProj[SI_MAX_CASCADES];  // 128..319
    float4 cameraPosition;   // xyz = 相机位置, w = 时间(秒)
    float4 sunDirection;     // xyz = 指向太阳的单位向量, w = 太阳强度
    float4 sunColor;         // rgb = 阳光颜色, a = 环境光强度
    float4 skyTop;           // rgb = 天顶色
    float4 skyHorizon;       // rgb = 地平线/雾色
    float4 shadowParams;     // x = 级联数, y = 阴影强度, z = Poisson 核半径统一缩放, w = 1/阴影图边长
    float4 cascadeSplits;    // x..w = 各级远距离(米)；3 级配置下 w 写 0，4 级配置下 w 为第 4 级
    float4 fogParams;        // x = 起始距离, y = 结束距离, z = 浓度, w = 高度衰减
    float4 windParams;       // x = 强度, y = 频率, z = 相位, w = 时间缩放
    float4 screenParams;     // xy = 分辨率, zw = 1/分辨率
    float4 ambientTint;      // rgb = 环境/阴影色(冷蓝紫), a = 暗部抬升量
    float4 waterFx;          // M4.5：xy = 小帆船世界 XZ, z = 泡沫环半径(米), w = 强度(0 = 关)
    float4 postParams;       // M5：x = Bloom 强度, y = 曝光, z = SSAO 强度, w = SSAO 世界半径(米)
    row_major float4x4 prevViewProj;  // M5b TAA：上一帧未抖动 viewProj（历史重投影）
    float4 taaParams;        // M5b：x = 历史权重, y = 上一帧历史可用, z/w = 当前抖动 NDC x/y
    float4 taaParams2;       // M5b：x/y = 上一帧抖动 NDC x/y, z = TAA 开关, w = 保留
    float4 shadowParams2;    // V-27：xyz = 各 1/2/3 级一个阴影纹素的世界尺寸(米), w = 保留
    // P1.5 H-06：主角逐帧顶点动画的两组姿态索引（绝对帧号，CPU 已处理循环环绕/钳制）
    //   heroAnim0 = (A0, A1, fracA, B0)，heroAnim1 = (B1, fracB, 混合权重, 保留)
    float4 heroAnim0;
    float4 heroAnim1;
    // P4 V-28：石灯点光（克制，最多 1 盏）
    //   pointLightPosRadius = xyz 世界位置（灯室中心）, w 影响半径(米)
    //   pointLightColorIntensity = rgb 暖色, a 强度（0 = 关闭）
    float4 pointLightPosRadius;
    float4 pointLightColorIntensity;
};

ConstantBuffer<PerFrameConstants> gFrame : register(b0);

#endif  // SI_SHARED_TYPES_H
