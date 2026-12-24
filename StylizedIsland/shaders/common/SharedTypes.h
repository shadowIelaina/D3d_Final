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
    float4 shadowParams;     // x = 级联数, y = 阴影强度, z = PCF 半径(纹素), w = 边缘淡出(未用)
    float4 cascadeSplits;    // x,y,z = 各级远距离(米), w = 阴影贴图纹素世界尺寸
    float4 fogParams;        // x = 起始距离, y = 结束距离, z = 浓度, w = 高度衰减
    float4 windParams;       // x = 强度, y = 频率, z = 相位, w = 时间缩放
    float4 screenParams;     // xy = 分辨率, zw = 1/分辨率
    float4 ambientTint;      // rgb = 环境/阴影色(冷蓝紫), a = 暗部抬升量
    float4 waterFx;          // M4.5：xy = 小帆船世界 XZ, z = 泡沫环半径(米), w = 强度(0 = 关)
    float4 postParams;       // M5：x = Bloom 强度, y = 曝光, z = SSAO 强度, w = SSAO 世界半径(米)
    row_major float4x4 prevViewProj;  // M5b TAA：上一帧未抖动 viewProj（历史重投影）
    float4 taaParams;        // M5b：x = 历史权重, y = 上一帧历史可用, z/w = 当前抖动 NDC x/y
    float4 taaParams2;       // M5b：x/y = 上一帧抖动 NDC x/y, z = TAA 开关, w = 保留
    float4 waterParams;      // M6：x = 泡沫格网胞元倍率(1=34m), y = 泡沫覆盖偏移(-0.4..0.4), z = 涌浪色带增益(1=默认), w = 白浪阈值偏移(负值=更多白浪)
    float4 waterParams2;     // M6：x = 岸线泡沫环速度(1=默认), yzw = 保留
};

ConstantBuffer<PerFrameConstants> gFrame : register(b0);

#endif  // SI_SHARED_TYPES_H
