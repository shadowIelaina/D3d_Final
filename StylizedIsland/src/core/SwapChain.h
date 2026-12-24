#pragma once
// DXGI 1.6 Flip Model 交换链：FLIP_DISCARD + ALLOW_TEARING，3 个后台缓冲
#include "core/D3D12Common.h"
#include "core/DescriptorHeap.h"

namespace si {

class Device;
class CommandQueue;

class SwapChain {
public:
    static constexpr uint32_t kBufferCount = 3;

    void Create(Device& device, CommandQueue& queue, HWND hwnd, uint32_t width, uint32_t height, bool vsync);
    void Destroy();

    // 重建后台缓冲（调用前必须已 WaitForGpu）
    void Resize(uint32_t width, uint32_t height);

    void Present(bool vsync, bool allowTearing);

    uint32_t CurrentBackBufferIndex() const { return m_swapChain->GetCurrentBackBufferIndex(); }
    bool Valid() const { return m_swapChain != nullptr; }
    ID3D12Resource* BackBuffer(uint32_t index) const { return m_buffers[index].Get(); }
    D3D12_CPU_DESCRIPTOR_HANDLE Rtv(uint32_t index) const { return m_rtvHeap.Cpu(index); }

    DXGI_FORMAT Format() const { return m_format; }
    uint32_t Width() const { return m_width; }
    uint32_t Height() const { return m_height; }
    float AspectRatio() const { return m_height ? static_cast<float>(m_width) / static_cast<float>(m_height) : 1.0f; }

private:
    void CreateBuffers(uint32_t width, uint32_t height);

    ComPtr<IDXGISwapChain4> m_swapChain;
    ComPtr<ID3D12Resource> m_buffers[kBufferCount];
    DescriptorHeap m_rtvHeap;
    ID3D12Device* m_device = nullptr;  // 非持有，用于重建 RTV
    DXGI_FORMAT m_format = DXGI_FORMAT_R8G8B8A8_UNORM;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    bool m_allowTearing = false;
};

}  // namespace si
