#include "core/FrameResources.h"

#include "core/Log.h"

namespace si {

void UploadArena::Create(ID3D12Device* device, uint64_t bytes, const wchar_t* debugName) {
    capacity = bytes;
    offset = 0;

    const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RESOURCE_DESC desc = BufferDesc(bytes);
    SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                             D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                             IID_PPV_ARGS(&resource)),
             "CreateCommittedResource(UploadArena)");
    if (debugName) resource->SetName(debugName);

    D3D12_RANGE readRange{0, 0};  // 只写不读
    SI_CHECK(resource->Map(0, &readRange, reinterpret_cast<void**>(&mapped)), "Map(UploadArena)");
}

void UploadArena::Destroy() {
    if (resource && mapped) {
        resource->Unmap(0, nullptr);
        mapped = nullptr;
    }
    resource.Reset();
    capacity = 0;
    offset = 0;
}

D3D12_GPU_VIRTUAL_ADDRESS UploadArena::Write(const void* data, uint64_t size, uint64_t alignment) {
    const uint64_t start = AlignUp(offset, alignment);
    if (start + size > capacity) throw std::runtime_error("每帧上传竞技场容量不足（需要增大 uploadBytesPerFrame）");
    std::memcpy(mapped + start, data, static_cast<size_t>(size));
    offset = start + size;
    return resource->GetGPUVirtualAddress() + start;
}

void FrameResources::Create(ID3D12Device* device, uint32_t count, uint64_t uploadBytesPerFrame) {
    m_slots.resize(count);
    for (uint32_t i = 0; i < count; ++i) {
        FrameSlot& slot = m_slots[i];
        SI_CHECK(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&slot.allocator)),
                 "CreateCommandAllocator");
        SI_CHECK(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, slot.allocator.Get(), nullptr,
                                           IID_PPV_ARGS(&slot.list)),
                 "CreateCommandList");
        SI_CHECK(slot.list->Close(), "CommandList::Close(初始)");
        slot.upload.Create(device, uploadBytesPerFrame, L"FrameUploadArena");
        slot.fenceValue = 0;
    }
    LogInfo("帧资源创建完成：%u 帧，每帧上传竞技场 %llu KB", count,
            static_cast<unsigned long long>(uploadBytesPerFrame / 1024));
}

void FrameResources::Destroy() {
    for (FrameSlot& slot : m_slots) {
        slot.upload.Destroy();
        slot.list.Reset();
        slot.allocator.Reset();
        slot.fenceValue = 0;
    }
    m_slots.clear();
}

}  // namespace si
