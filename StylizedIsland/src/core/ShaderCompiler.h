#pragma once
// 运行时 DXC 编译：从 shaders/ 目录读 .hlsl，编译出 DXIL，失败时抛出带 DXC 原文的错误
// 注意：dxcapi.h 依赖 windows.h 中的 COM/ SAL 定义，必须先包含 D3D12Common.h
#include "core/D3D12Common.h"

#include <dxcapi.h>

#include <string>
#include <vector>

namespace si {

class ShaderCompiler {
public:
    void Create(const std::wstring& shaderRoot);
    void Destroy();

    // relativePath 相对 shaderRoot；target 建议传 VsProfile()/PsProfile()。
    // 为防止误用：target 以 vs_/ps_ 开头时会自动对齐设备实际支持的 profile（见 SetDeviceProfiles）。
    ComPtr<IDxcBlob> Compile(const std::wstring& relativePath, const wchar_t* entry, const wchar_t* target,
                             const std::vector<std::wstring>& defines = {});

    // 设备创建后调用：设置 DXC 目标 profile（由 Device::VsProfile()/PsProfile() 提供）
    void SetDeviceProfiles(const wchar_t* vsProfile, const wchar_t* psProfile);
    const wchar_t* VsProfile() const { return m_vsProfile.c_str(); }
    const wchar_t* PsProfile() const { return m_psProfile.c_str(); }

    const std::wstring& Root() const { return m_root; }

private:
    ComPtr<IDxcUtils> m_utils;
    ComPtr<IDxcCompiler3> m_compiler;
    ComPtr<IDxcIncludeHandler> m_include;
    std::wstring m_root;
    std::wstring m_vsProfile = L"vs_6_0";
    std::wstring m_psProfile = L"ps_6_0";
};

}  // namespace si
