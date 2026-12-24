#pragma once
// 单个图形命令队列 + Fence 同步
#include "core/D3D12Common.h"

namespace si {

class CommandQueue {
public:
    void Create(ID3D12Device* device, D3D12_COMMAND_LIST_TYPE type = D3D12_COMMAND_LIST_TYPE_DIRECT);
    void Destroy();

    ID3D12CommandQueue* Get() const { return m_queue.Get(); }
    D3D12_COMMAND_LIST_TYPE Type() const { return m_type; }

    void Execute(ID3D12GraphicsCommandList* list);

    // 插入 fence 信号，返回该信号值
    uint64_t Signal();
    // 等待指定 fence 值完成（阻塞 CPU）
    void WaitForFenceValue(uint64_t value);
    // 当前已完成的 fence 值
    uint64_t CompletedValue() const;

    // 等待 GPU 空闲（重建/销毁资源前必须调用）
    void Flush();

    // GPU 时间戳频率（GpuProfiler 使用）
    uint64_t TimestampFrequency() const;

private:
    ComPtr<ID3D12CommandQueue> m_queue;
    ComPtr<ID3D12Fence> m_fence;
    HANDLE m_event = nullptr;
    uint64_t m_nextFenceValue = 1;
    D3D12_COMMAND_LIST_TYPE m_type = D3D12_COMMAND_LIST_TYPE_DIRECT;
};

}  // namespace si
