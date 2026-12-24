#pragma once
// 一次性上传工具：把 CPU 数据搬进 DEFAULT 堆资源（纹理/静态缓冲），
// 内部自建临时的命令列表并阻塞等待完成；用于初始化阶段，以及 M6 运行时重烘 Ramp LUT（256×8 小纹理）。
#include <string>
#include <vector>

#include "core/D3D12Common.h"

namespace si {

class Device;
class CommandQueue;

class Uploader {
public:
    void Create(Device& device, CommandQueue& queue);
    void Destroy();

    // 上传二维纹理（RGBA/R8 等单平面格式），上传后自动转到 PIXEL_SHADER_RESOURCE。
    // initialState：目标资源当前状态。新建资源为 COPY_DEST（默认）；M6 运行时重烘 Ramp LUT 时为
    // PIXEL_SHADER_RESOURCE（会先补一次 → COPY_DEST 屏障）。会阻塞等待 GPU 拷贝完成。
    void UploadTexture2D(ID3D12Resource* dst, const void* data, uint32_t width, uint32_t height,
                         DXGI_FORMAT format, D3D12_RESOURCE_STATES initialState = D3D12_RESOURCE_STATE_COPY_DEST);

    // 上传整块缓冲（dst 创建时需为 COPY_DEST）；finalState 非 COPY_DEST 时额外补一次状态转换
    void UploadBuffer(ID3D12Resource* dst, const void* data, uint64_t size, uint64_t dstOffset = 0,
                      D3D12_RESOURCE_STATES finalState = D3D12_RESOURCE_STATE_COPY_DEST);

private:
    void Begin();
    void EndAndWait();

    Device* m_device = nullptr;
    CommandQueue* m_queue = nullptr;
    ComPtr<ID3D12CommandAllocator> m_allocator;
    ComPtr<ID3D12GraphicsCommandList> m_list;
    std::vector<ComPtr<ID3D12Resource>> m_tempBuffers;
    bool m_open = false;
};

}  // namespace si
