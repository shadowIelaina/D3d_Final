#pragma once
// GPU 逐 Pass 计时：每帧一组 Timestamp Query，帧末 Resolve 到读回缓冲，
// 在下一轮复用该帧时（此时 GPU 已完成）读回并换算成毫秒。
#include <string>

#include "core/D3D12Common.h"

namespace si {

class GpuProfiler {
public:
    static constexpr uint32_t kMaxPasses = 16;

    void Create(ID3D12Device* device, ID3D12CommandQueue* queue, uint32_t frames, uint32_t maxPasses);
    void Destroy();

    void BeginFrame(ID3D12GraphicsCommandList* list, uint32_t frame);
    void BeginPass(ID3D12GraphicsCommandList* list, uint32_t frame, uint32_t slot, const char* name);
    void EndPass(ID3D12GraphicsCommandList* list, uint32_t frame, uint32_t slot);
    // 帧末调用：把 GPU 时间戳解析到该帧的读回缓冲
    void Resolve(ID3D12GraphicsCommandList* list, uint32_t frame);
    // 复用该帧之前调用：读回上一轮结果（数据此时已就绪）
    void Collect(uint32_t frame);

    uint32_t PassCount(uint32_t frame) const;
    const char* PassName(uint32_t frame, uint32_t slot) const;
    float PassMs(uint32_t frame, uint32_t slot) const;
    float TotalMs(uint32_t frame) const;

private:
    struct FrameData {
        ComPtr<ID3D12QueryHeap> queryHeap;
        ComPtr<ID3D12Resource> resolveBuffer;  // DEFAULT 堆，Resolve 目标（COPY_DEST）
        ComPtr<ID3D12Resource> readback;      // UPLOAD 堆，CPU 读回
        uint64_t* timestamps = nullptr;       // 映射指针
        float ms[kMaxPasses] = {};
        std::string names[kMaxPasses];
        uint32_t count = 0;
        bool resolved = false;
    };

    uint32_t m_frames = 0;
    uint32_t m_maxPasses = kMaxPasses;
    uint64_t m_frequency = 1;
    FrameData m_data[8] = {};
};

}  // namespace si
