#pragma once
// 描述符堆：线性分配，支持按索引取 CPU/GPU 句柄。
// M0 只需要 RTV 堆 + 一个 shader-visible CBV_SRV_UAV 堆（HUD 字体图集）。
#include <vector>

#include "core/D3D12Common.h"

namespace si {

class DescriptorHeap {
public:
    void Create(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t capacity, bool shaderVisible,
                const wchar_t* debugName = nullptr);
    void Destroy();

    ID3D12DescriptorHeap* Get() const { return m_heap.Get(); }

    uint32_t Capacity() const { return m_capacity; }
    uint32_t Allocated() const { return m_next; }
    uint32_t Increment() const { return m_increment; }

    D3D12_CPU_DESCRIPTOR_HANDLE Cpu(uint32_t index) const;
    D3D12_GPU_DESCRIPTOR_HANDLE Gpu(uint32_t index) const;

    // 线性分配 count 个连续描述符，返回起始索引
    uint32_t Allocate(uint32_t count = 1);
    void Reset() { m_next = 0; }

private:
    ComPtr<ID3D12DescriptorHeap> m_heap;
    D3D12_DESCRIPTOR_HEAP_TYPE m_type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    uint32_t m_capacity = 0;
    uint32_t m_next = 0;
    uint32_t m_increment = 0;
};

}  // namespace si
