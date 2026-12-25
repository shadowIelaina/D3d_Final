#pragma once
// DXGI 工厂 + 物理适配器 + D3D12 设备
// 注意：本机没有 d3d12SDKLayers.dll（D3D12 调试层组件缺失），因此调试层只是"尽力启用"：
// D3D12GetDebugInterface 失败时静默降级，不影响运行。
#include <string>

#include "core/D3D12Common.h"

namespace si {

class Device {
public:
    void Create();
    void Destroy();

    ID3D12Device* Get() const { return m_device.Get(); }
    ID3D12Device* operator->() const { return m_device.Get(); }
    IDXGIFactory6* Factory() const { return m_factory.Get(); }
    IDXGIAdapter4* Adapter() const { return m_adapter.Get(); }

    const std::wstring& AdapterName() const { return m_adapterName; }
    bool DebugLayerEnabled() const { return m_debugEnabled; }
    bool TearingSupported() const { return m_tearingSupported; }

    // 引擎支持的最高着色器模型；VsProfile()/PsProfile() 给出实际 DXC 目标 profile（如 vs_6_5 / ps_6_5）。
    // 注意：profile 不能高于设备最高 SM，否则 CreateGraphicsPipelineState 会返回 E_INVALIDARG。
    D3D_SHADER_MODEL MaxShaderModel() const { return m_maxShaderModel; }
    const wchar_t* VsProfile() const { return m_vsProfile.c_str(); }
    const wchar_t* PsProfile() const { return m_psProfile.c_str(); }

    // 设备是否已丢失（每个 Present / Execute 后检查）
    void CheckDeviceRemoved() const;

    // M7：进程本地显存用量（MB，DXGI 1.4 QueryVideoMemoryInfo，LOCAL 段）；适配器或接口不支持时返回 -1
    int LocalVideoMemoryUsedMB() const;

private:
    void CreateFactory();
    void PickAdapter();
    void CreateDeviceObject();

    ComPtr<IDXGIFactory6> m_factory;
    ComPtr<IDXGIAdapter4> m_adapter;
    ComPtr<ID3D12Device> m_device;
    std::wstring m_adapterName;
    bool m_debugEnabled = false;
    bool m_tearingSupported = false;
    D3D_SHADER_MODEL m_maxShaderModel = D3D_SHADER_MODEL_6_0;
    std::wstring m_vsProfile = L"vs_6_0";
    std::wstring m_psProfile = L"ps_6_0";
};

}  // namespace si
