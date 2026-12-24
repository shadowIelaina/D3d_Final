#include "core/SwapChain.h"

#include "core/CommandQueue.h"
#include "core/Device.h"
#include "core/Log.h"

namespace si {

void SwapChain::Create(Device& device, CommandQueue& queue, HWND hwnd, uint32_t width, uint32_t height, bool vsync) {
    m_device = device.Get();
    m_width = width;
    m_height = height;
    m_format = DXGI_FORMAT_R8G8B8A8_UNORM;
    m_allowTearing = device.TearingSupported();

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = width;
    desc.Height = height;
    desc.Format = m_format;
    desc.Stereo = FALSE;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = kBufferCount;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    desc.Flags = m_allowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;

    ComPtr<IDXGISwapChain1> swapChain1;
    const HRESULT hr = device.Factory()->CreateSwapChainForHwnd(queue.Get(), hwnd, &desc, nullptr, nullptr, &swapChain1);
    if (FAILED(hr) && m_allowTearing) {
        // 极少数驱动不接受 tearing 标志，退回普通 Flip
        m_allowTearing = false;
        desc.Flags = 0;
        SI_CHECK(device.Factory()->CreateSwapChainForHwnd(queue.Get(), hwnd, &desc, nullptr, nullptr, &swapChain1),
                 "CreateSwapChainForHwnd");
    } else {
        SI_CHECK(hr, "CreateSwapChainForHwnd");
    }

    // 禁用 DXGI 的 ALT+ENTER 全屏切换，避免与自有状态机冲突
    device.Factory()->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    SI_CHECK(swapChain1.As(&m_swapChain), "QueryInterface(IDXGISwapChain4)");
    m_swapChain->SetMaximumFrameLatency(kBufferCount - 1);

    m_rtvHeap.Create(device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kBufferCount, false, L"SwapChainRTV");
    CreateBuffers(width, height);

    LogInfo("交换链创建完成: %ux%u, 格式 R8G8B8A8_UNORM, Flip模型 x%u, VSync=%s", width, height, kBufferCount,
            vsync ? "开" : "关");
}

void SwapChain::CreateBuffers(uint32_t width, uint32_t height) {
    m_width = width;
    m_height = height;
    for (uint32_t i = 0; i < kBufferCount; ++i) {
        SI_CHECK(m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_buffers[i])), "SwapChain::GetBuffer");
        D3D12_RENDER_TARGET_VIEW_DESC rtv{};
        rtv.Format = m_format;
        rtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        rtv.Texture2D.MipSlice = 0;
        rtv.Texture2D.PlaneSlice = 0;
        m_device->CreateRenderTargetView(m_buffers[i].Get(), &rtv, m_rtvHeap.Cpu(i));
    }
}

void SwapChain::Destroy() {
    for (uint32_t i = 0; i < kBufferCount; ++i) m_buffers[i].Reset();
    m_rtvHeap.Destroy();
    m_swapChain.Reset();
    m_device = nullptr;
}

void SwapChain::Resize(uint32_t width, uint32_t height) {
    if (!m_swapChain || width == 0 || height == 0) return;
    if (width == m_width && height == m_height) return;

    for (uint32_t i = 0; i < kBufferCount; ++i) m_buffers[i].Reset();

    const UINT flags = m_allowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
    SI_CHECK(m_swapChain->ResizeBuffers(kBufferCount, width, height, m_format, flags), "ResizeBuffers");
    CreateBuffers(width, height);
    LogInfo("交换链重建: %ux%u", width, height);
}

void SwapChain::Present(bool vsync, bool allowTearing) {
    const UINT flags = (!vsync && allowTearing && m_allowTearing) ? DXGI_PRESENT_ALLOW_TEARING : 0;
    SI_CHECK(m_swapChain->Present(vsync ? 1 : 0, flags), "SwapChain::Present");
}

}  // namespace si
