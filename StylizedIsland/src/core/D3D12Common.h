#pragma once
// ─────────────────────────────────────────────────────────────
// 通用 D3D12 / COM 基础设施（不依赖任何第三方库，不使用 d3dx12.h）
// 约定：所有 GPU 资源创建失败都抛异常；设备丢失单独抛 DeviceLostError，
//       由主循环捕获后重建整个 GPU 侧（见 Renderer::HandleDeviceLost）。
// ─────────────────────────────────────────────────────────────

#include <windows.h>
#include <wrl/client.h>
#include <dxgi1_6.h>
#include <d3d12.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>

using Microsoft::WRL::ComPtr;

namespace si {

// ── HRESULT 文本化 ──────────────────────────────────────────
inline const char* HrName(HRESULT hr) {
    switch (hr) {
        case S_OK: return "S_OK";
        case E_FAIL: return "E_FAIL";
        case E_INVALIDARG: return "E_INVALIDARG";
        case E_OUTOFMEMORY: return "E_OUTOFMEMORY";
        case E_NOTIMPL: return "E_NOTIMPL";
        case E_NOINTERFACE: return "E_NOINTERFACE";
        case DXGI_ERROR_DEVICE_REMOVED: return "DXGI_ERROR_DEVICE_REMOVED";
        case DXGI_ERROR_DEVICE_HUNG: return "DXGI_ERROR_DEVICE_HUNG";
        case DXGI_ERROR_DEVICE_RESET: return "DXGI_ERROR_DEVICE_RESET";
        case DXGI_ERROR_DRIVER_INTERNAL_ERROR: return "DXGI_ERROR_DRIVER_INTERNAL_ERROR";
        case DXGI_ERROR_INVALID_CALL: return "DXGI_ERROR_INVALID_CALL";
        case DXGI_ERROR_UNSUPPORTED: return "DXGI_ERROR_UNSUPPORTED";
        case DXGI_ERROR_NOT_CURRENTLY_AVAILABLE: return "DXGI_ERROR_NOT_CURRENTLY_AVAILABLE";
        case DXGI_ERROR_SDK_COMPONENT_MISSING: return "DXGI_ERROR_SDK_COMPONENT_MISSING";
        default: return "UNKNOWN";
    }
}

// 设备丢失（可恢复）：调用方应该丢弃所有 GPU 资源后重建
class DeviceLostError : public std::runtime_error {
public:
    explicit DeviceLostError(HRESULT hr)
        : std::runtime_error(std::string("GPU 设备丢失: ") + HrName(hr)), m_hr(hr) {}
    HRESULT Code() const { return m_hr; }

private:
    HRESULT m_hr;
};

inline bool IsDeviceLostHr(HRESULT hr) {
    return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_HUNG || hr == DXGI_ERROR_DEVICE_RESET;
}

// 统一的结果检查：失败即抛（设备丢失抛 DeviceLostError）
inline void Check(HRESULT hr, const char* what, int line) {
    if (SUCCEEDED(hr)) return;
    if (IsDeviceLostHr(hr)) throw DeviceLostError(hr);
    char buf[512];
    std::snprintf(buf, sizeof(buf), "%s 失败: hr=0x%08X (%s) [行 %d]", what, static_cast<unsigned>(hr), HrName(hr), line);
    throw std::runtime_error(buf);
}

#define SI_CHECK(hr, what) ::si::Check((hr), (what), __LINE__)

// ── 小工具 ──────────────────────────────────────────────────
inline uint64_t AlignUp(uint64_t v, uint64_t a) { return (v + a - 1) & ~(a - 1); }

// 资源屏障（代替 d3dx12.h 中的 CD3DX12_RESOURCE_BARRIER）
inline D3D12_RESOURCE_BARRIER MakeTransition(ID3D12Resource* res, D3D12_RESOURCE_STATES before,
                                            D3D12_RESOURCE_STATES after,
                                            uint32_t subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    b.Transition.pResource = res;
    b.Transition.Subresource = subresource;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    return b;
}

inline D3D12_RESOURCE_BARRIER MakeAliasing(ID3D12Resource* before, ID3D12Resource* after) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
    b.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    b.Aliasing.pResourceBefore = before;
    b.Aliasing.pResourceAfter = after;
    return b;
}

inline D3D12_RESOURCE_BARRIER MakeUavBarrier(ID3D12Resource* res) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    b.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    b.UAV.pResource = res;
    return b;
}

// ── 常用资源描述构造 ────────────────────────────────────────
inline D3D12_HEAP_PROPERTIES HeapProps(D3D12_HEAP_TYPE type) {
    D3D12_HEAP_PROPERTIES p{};
    p.Type = type;
    p.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    p.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    p.CreationNodeMask = 1;
    p.VisibleNodeMask = 1;
    return p;
}

inline D3D12_RESOURCE_DESC BufferDesc(uint64_t bytes, D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Alignment = 0;
    d.Width = bytes;
    d.Height = 1;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.Format = DXGI_FORMAT_UNKNOWN;
    d.SampleDesc.Count = 1;
    d.SampleDesc.Quality = 0;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    d.Flags = flags;
    return d;
}

inline D3D12_RESOURCE_DESC Texture2DDesc(uint32_t w, uint32_t h, DXGI_FORMAT format, uint32_t mips = 1,
                                       D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Alignment = 0;
    d.Width = w;
    d.Height = h;
    d.DepthOrArraySize = 1;
    d.MipLevels = static_cast<uint16_t>(mips);
    d.Format = format;
    d.SampleDesc.Count = 1;
    d.SampleDesc.Quality = 0;
    d.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    d.Flags = flags;
    return d;
}

}  // namespace si
