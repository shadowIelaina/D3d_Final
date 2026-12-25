#include "core/Device.h"

#include <algorithm>

#include "core/Log.h"

namespace si {

void Device::Create() {
    CreateFactory();
    PickAdapter();
    CreateDeviceObject();

    // 撕裂（AllowTearing）支持用于无 VSync 时 Present(0, ALLOW_TEARING)
    {
        ComPtr<IDXGIFactory5> f5;
        if (SUCCEEDED(m_factory.As(&f5))) {
            BOOL allow = FALSE;
            if (SUCCEEDED(f5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow, sizeof(allow))))
                m_tearingSupported = (allow == TRUE);
        }
    }

    D3D12_FEATURE_DATA_SHADER_MODEL sm{D3D_SHADER_MODEL_6_6};
    if (FAILED(m_device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm)))) {
        sm.HighestShaderModel = D3D_SHADER_MODEL_6_0;
    }
    m_maxShaderModel = sm.HighestShaderModel;

    // DXC 目标 profile 不能高于设备支持的最高 SM（如 RTX 30 系最高 6.5，用 6.6 编出的 DXIL 建 PSO 会 E_INVALIDARG）
    // D3D_SHADER_MODEL 编码：高 4 位主版本、低 4 位次版本（0x65 = 6.5）
    const unsigned minor = std::min<unsigned>(static_cast<unsigned>(m_maxShaderModel) & 0xFu, 6u);
    m_vsProfile = L"vs_6_" + std::to_wstring(minor);
    m_psProfile = L"ps_6_" + std::to_wstring(minor);

    LogInfo("适配器: %ls, 调试层=%s, 撕裂=%s, 最高SM=%d.%d (profile %ls / %ls)",
            m_adapterName.c_str(), m_debugEnabled ? "开" : "关（SDK 组件缺失，已降级）",
            m_tearingSupported ? "支持" : "不支持",
            (m_maxShaderModel >> 4) & 0xF, m_maxShaderModel & 0xF,
            m_vsProfile.c_str(), m_psProfile.c_str());
}

void Device::Destroy() {
    m_device.Reset();
    m_adapter.Reset();
    m_factory.Reset();
}

void Device::CreateFactory() {
    // 尝试启用 D3D12 调试层（本机缺 d3d12SDKLayers.dll 时会失败，属预期）
    ComPtr<ID3D12Debug> debug;
    if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) {
        debug->EnableDebugLayer();
        m_debugEnabled = true;
    } else {
        LogWarn("D3D12 调试层不可用（d3d12SDKLayers.dll 缺失），以普通模式运行");
    }

    UINT flags = m_debugEnabled ? DXGI_CREATE_FACTORY_DEBUG : 0;
    HRESULT hr = CreateDXGIFactory2(flags, IID_PPV_ARGS(&m_factory));
    if (FAILED(hr) && flags != 0) {
        // 调试工厂也依赖 SDK 组件，失败则退回普通工厂
        m_debugEnabled = false;
        hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&m_factory));
    }
    SI_CHECK(hr, "CreateDXGIFactory2");
}

void Device::PickAdapter() {
    // 优先高性能独显
    ComPtr<IDXGIAdapter4> chosen;
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter4> adapter;
        HRESULT hr = m_factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                           IID_PPV_ARGS(&adapter));
        if (hr == DXGI_ERROR_NOT_FOUND) break;
        if (FAILED(hr)) break;

        DXGI_ADAPTER_DESC3 desc{};
        if (FAILED(adapter->GetDesc3(&desc))) continue;
        if (desc.Flags & DXGI_ADAPTER_FLAG3_SOFTWARE) continue;

        if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr))) {
            chosen = adapter;
            break;
        }
    }

    // 退路：任意适配器（含 WARP 软件适配器）
    if (!chosen) {
        for (UINT i = 0;; ++i) {
            ComPtr<IDXGIAdapter1> adapter;
            if (m_factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND) break;
            if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr)) &&
                SUCCEEDED(adapter.As(&chosen))) {
                break;
            }
        }
    }

    if (chosen) {
        m_adapter = chosen;
        DXGI_ADAPTER_DESC3 desc{};
        if (SUCCEEDED(m_adapter->GetDesc3(&desc))) m_adapterName = desc.Description;
        return;
    }

    // 实在找不到：用 nullptr 适配器创建（D3D12 会选系统默认适配器）
    LogWarn("未枚举到可用适配器，改用 D3D12 默认适配器");
    m_adapterName = L"默认适配器";
}

void Device::CreateDeviceObject() {
    // 逐级降级：12_2 → 12_1 → 12_0 → 11_0
    const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_12_2,
        D3D_FEATURE_LEVEL_12_1,
        D3D_FEATURE_LEVEL_12_0,
        D3D_FEATURE_LEVEL_11_0,
    };
    HRESULT last = E_FAIL;
    for (D3D_FEATURE_LEVEL fl : levels) {
        last = D3D12CreateDevice(m_adapter.Get(), fl, IID_PPV_ARGS(&m_device));
        if (SUCCEEDED(last)) {
            LogInfo("D3D12 设备创建成功，Feature Level = 0x%X", static_cast<unsigned>(fl));
            return;
        }
    }
    SI_CHECK(last, "D3D12CreateDevice");
}

void Device::CheckDeviceRemoved() const {
    if (!m_device) return;
    const HRESULT reason = m_device->GetDeviceRemovedReason();
    if (FAILED(reason)) throw DeviceLostError(reason);
}

int Device::LocalVideoMemoryUsedMB() const {
    if (!m_adapter) return -1;
    ComPtr<IDXGIAdapter3> adapter3;
    if (FAILED(m_adapter.As(&adapter3)) || !adapter3) return -1;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (FAILED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) return -1;
    return static_cast<int>(info.CurrentUsage / (1024ull * 1024ull));
}

}  // namespace si
