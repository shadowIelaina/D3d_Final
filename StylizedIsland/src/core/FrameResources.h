#pragma once
// 3 帧资源环形缓冲：每帧一套 CommandAllocator + CommandList + 上传竞技场 + fence 值。
// 常量/顶点等每帧数据都写进本帧的 UploadArena，永不重建资源。
#include <vector>

#include "core/D3D12Common.h"

namespace si {

// UPLOAD 堆线性竞技场（CPU 可写、GPU 只读），每帧 Reset() 后重新分配
struct UploadArena {
    ComPtr<ID3D12Resource> resource;
    uint8_t* mapped = nullptr;
    uint64_t capacity = 0;
    uint64_t offset = 0;

    void Create(ID3D12Device* device, uint64_t bytes, const wchar_t* debugName = nullptr);
    void Destroy();

    void Reset() { offset = 0; }

    // 写入数据并返回 GPU 虚拟地址；alignment 通常 256（常量缓冲）或 16（顶点）
    D3D12_GPU_VIRTUAL_ADDRESS Write(const void* data, uint64_t size, uint64_t alignment = 256);
};

struct FrameSlot {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList6> list;
    uint64_t fenceValue = 0;
    UploadArena upload;
};

class FrameResources {
public:
    void Create(ID3D12Device* device, uint32_t count, uint64_t uploadBytesPerFrame);
    void Destroy();

    FrameSlot& operator[](uint32_t i) { return m_slots[i]; }
    const FrameSlot& operator[](uint32_t i) const { return m_slots[i]; }
    uint32_t Count() const { return static_cast<uint32_t>(m_slots.size()); }

private:
    std::vector<FrameSlot> m_slots;
};

}  // namespace si
