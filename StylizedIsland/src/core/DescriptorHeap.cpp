#include "core/DescriptorHeap.h"

#include "core/Log.h"

namespace si {

void DescriptorHeap::Create(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t capacity,
                            bool shaderVisible, const wchar_t* debugName) {
    m_type = type;
    m_capacity = capacity;
    m_next = 0;

    D3D12_DESCRIPTOR_HEAP_DESC desc{};
    desc.Type = type;
    desc.NumDescriptors = capacity;
    desc.Flags = shaderVisible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    desc.NodeMask = 0;
    SI_CHECK(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_heap)), "CreateDescriptorHeap");
    if (debugName) m_heap->SetName(debugName);

    m_increment = device->GetDescriptorHandleIncrementSize(type);
}

void DescriptorHeap::Destroy() {
    m_heap.Reset();
    m_capacity = 0;
    m_next = 0;
}

D3D12_CPU_DESCRIPTOR_HANDLE DescriptorHeap::Cpu(uint32_t index) const {
    D3D12_CPU_DESCRIPTOR_HANDLE h = m_heap->GetCPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<SIZE_T>(index) * m_increment;
    return h;
}

D3D12_GPU_DESCRIPTOR_HANDLE DescriptorHeap::Gpu(uint32_t index) const {
    D3D12_GPU_DESCRIPTOR_HANDLE h = m_heap->GetGPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<uint64_t>(index) * m_increment;
    return h;
}

uint32_t DescriptorHeap::Allocate(uint32_t count) {
    if (m_next + count > m_capacity) throw std::runtime_error("描述符堆已耗尽（容量不足）");
    const uint32_t index = m_next;
    m_next += count;
    return index;
}

}  // namespace si
