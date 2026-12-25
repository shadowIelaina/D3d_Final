#include "core/Uploader.h"

#include "core/CommandQueue.h"
#include "core/Device.h"
#include "core/Log.h"

namespace si {

void Uploader::Create(Device& device, CommandQueue& queue) {
    m_device = &device;
    m_queue = &queue;
    SI_CHECK(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_allocator)),
             "Uploader::CreateCommandAllocator");
    SI_CHECK(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_allocator.Get(), nullptr,
                                       IID_PPV_ARGS(&m_list)),
             "Uploader::CreateCommandList");
    SI_CHECK(m_list->Close(), "Uploader::Close");
}

void Uploader::Destroy() {
    m_tempBuffers.clear();
    m_list.Reset();
    m_allocator.Reset();
    m_device = nullptr;
    m_queue = nullptr;
}

void Uploader::Begin() {
    if (m_open) return;
    SI_CHECK(m_allocator->Reset(), "Uploader::Allocator::Reset");
    SI_CHECK(m_list->Reset(m_allocator.Get(), nullptr), "Uploader::List::Reset");
    m_open = true;
}

void Uploader::EndAndWait() {
    if (!m_open) return;
    SI_CHECK(m_list->Close(), "Uploader::List::Close");
    m_queue->Execute(m_list.Get());
    m_queue->Flush();          // 等 GPU 拷完
    m_tempBuffers.clear();     // 临时上传缓冲可以释放
    m_open = false;
}

void Uploader::UploadTexture2D(ID3D12Resource* dst, const void* data, uint32_t width, uint32_t height,
                               DXGI_FORMAT format, D3D12_RESOURCE_STATES beforeState) {
    ID3D12Device* device = m_device->Get();

    D3D12_RESOURCE_DESC desc = dst->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    uint32_t numRows = 0;
    uint64_t rowSizeInBytes = 0;
    uint64_t totalBytes = 0;
    device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, &numRows, &rowSizeInBytes, &totalBytes);

    // 源数据行宽（当前只用到 1 字节/像素与 4 字节/像素两种格式）
    uint32_t bytesPerPixel = 4;
    switch (format) {
        case DXGI_FORMAT_R8_UNORM:
        case DXGI_FORMAT_R8_UINT:
            bytesPerPixel = 1;
            break;
        case DXGI_FORMAT_R8G8_UNORM:
            bytesPerPixel = 2;
            break;
        default:
            bytesPerPixel = 4;
            break;
    }
    const uint32_t srcRowPitch = width * bytesPerPixel;

    ComPtr<ID3D12Resource> staging;
    const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RESOURCE_DESC bufferDesc = BufferDesc(totalBytes);
    SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bufferDesc,
                                             D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&staging)),
             "Uploader::CreateStaging");

    uint8_t* mapped = nullptr;
    D3D12_RANGE readRange{0, 0};
    SI_CHECK(staging->Map(0, &readRange, reinterpret_cast<void**>(&mapped)), "Uploader::MapStaging");
    for (uint32_t y = 0; y < height; ++y) {
        std::memcpy(mapped + footprint.Offset + static_cast<uint64_t>(y) * footprint.Footprint.RowPitch,
                    static_cast<const uint8_t*>(data) + static_cast<uint64_t>(y) * srcRowPitch, srcRowPitch);
    }
    staging->Unmap(0, nullptr);

    Begin();
    D3D12_TEXTURE_COPY_LOCATION srcLoc{};
    srcLoc.pResource = staging.Get();
    srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    srcLoc.PlacedFootprint = footprint;

    D3D12_TEXTURE_COPY_LOCATION dstLoc{};
    dstLoc.pResource = dst;
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dstLoc.SubresourceIndex = 0;

    // 新建纹理处于 COPY_DEST，无需前置屏障；运行期重传（当前处于 PIXEL_SHADER_RESOURCE 等状态）先转回 COPY_DEST
    if (beforeState != D3D12_RESOURCE_STATE_COPY_DEST) {
        D3D12_RESOURCE_BARRIER toCopy =
            MakeTransition(dst, beforeState, D3D12_RESOURCE_STATE_COPY_DEST);
        m_list->ResourceBarrier(1, &toCopy);
    }
    m_list->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

    D3D12_RESOURCE_BARRIER toSrv =
        MakeTransition(dst, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    m_list->ResourceBarrier(1, &toSrv);

    m_tempBuffers.push_back(staging);
    EndAndWait();
}

void Uploader::UploadBuffer(ID3D12Resource* dst, const void* data, uint64_t size, uint64_t dstOffset,
                            D3D12_RESOURCE_STATES finalState) {
    ID3D12Device* device = m_device->Get();

    ComPtr<ID3D12Resource> staging;
    const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RESOURCE_DESC bufferDesc = BufferDesc(size);
    SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bufferDesc,
                                             D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&staging)),
             "Uploader::CreateStagingBuffer");

    uint8_t* mapped = nullptr;
    D3D12_RANGE readRange{0, 0};
    SI_CHECK(staging->Map(0, &readRange, reinterpret_cast<void**>(&mapped)), "Uploader::MapStagingBuffer");
    std::memcpy(mapped, data, static_cast<size_t>(size));
    staging->Unmap(0, nullptr);

    Begin();
    m_list->CopyBufferRegion(dst, dstOffset, staging.Get(), 0, size);
    if (finalState != D3D12_RESOURCE_STATE_COPY_DEST) {
        D3D12_RESOURCE_BARRIER barrier =
            MakeTransition(dst, D3D12_RESOURCE_STATE_COPY_DEST, finalState, 0);
        m_list->ResourceBarrier(1, &barrier);
    }
    m_tempBuffers.push_back(staging);
    EndAndWait();
}

}  // namespace si
