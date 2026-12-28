#pragma once
// 水面 Pass（M2）：全屏解析海面（无顶点缓冲、无 DSV），
// 采样主深度（t3）与 Ramp LUT（t1）完成遮挡剔除 / 水深分层色 / 白沫 / 菲涅尔 / 焦散混合。
// A-06：新增 b1 常量 WakeConstants —— 船尾航迹 24 点环形缓冲（0.12 s 采样、寿命 2.5 s），
//       三帧环形 upload 缓冲避免帧内读写冲突；不动 PerFrameConstants。
// V-25：水面接收阴影 —— 根签名补 s1 比较采样器（与地形/植被/道具同一套 V-20 软阴影 + V-21 级联混合），
//       阴影图沿用 SRV 表里的 t2（与地形共用），阴影相关常量仍走 b0 PerFrameConstants，不新增字段。
#include "core/D3D12Common.h"
#include "core/DescriptorHeap.h"
#include "render/FrameConstants.h"

#include <cstdint>

namespace si {

class ShaderCompiler;

// ── A-06 航迹常量（与 Water.hlsl 的 cbuffer gWake 布局逐字节一致） ──
inline constexpr uint32_t kWakeMaxPoints = 24;   // 环形缓冲点数（BoatController 侧同名常量需一致）
inline constexpr float kWakeLifetime = 2.5f;     // 航迹寿命（秒）
inline constexpr float kWakeSampleInterval = 0.12f;  // 采样间隔（秒）

struct WakePointCB {
    float x;        // 世界 XZ
    float z;
    float birth;    // 采样时刻（秒，GameSession 时钟）
    float pad;
};

struct alignas(16) WakeConstantsCB {
    uint32_t count;              // 有效采样点数（≤ 24）
    float nowTime;               // 当前时间（秒）
    float lifetime;              // = kWakeLifetime
    float sampleInterval;        // = kWakeSampleInterval
    WakePointCB points[kWakeMaxPoints];  // 24 × 16 B = 384 B；总 400 B
};

class WaterPass {
public:
    void Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat);
    void Destroy();

    // srvTableBase = 连续 4 张 SRV 的起始索引：t0=splat, t1=ramp, t2=shadow, t3=depth
    void Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                D3D12_CPU_DESCRIPTOR_HANDLE rtv, uint32_t width, uint32_t height, DescriptorHeap& srvHeap,
                uint32_t srvTableBase);

    // A-06：每帧写入航迹常量（内部三帧环形槽位，GPU 读上一帧槽位互不干扰）
    void UpdateWake(const WakeConstantsCB& wake);

    bool Valid() const { return m_pso != nullptr; }

private:
    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_pso;

    // A-06：3 帧 × 512 B 的 UPLOAD 堆常量缓冲（常驻映射，每帧写一个槽位）
    static constexpr uint32_t kWakeSlots = 3;
    static constexpr uint32_t kWakeSlotStride = 512;  // CBV 步进对齐
    ComPtr<ID3D12Resource> m_wakeCB;
    uint8_t* m_wakeMapped = nullptr;
    uint32_t m_wakeFrameCounter = 0;
};

}  // namespace si

