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

    // relativePath 相对 shaderRoot；target 形如 L"vs_6_6"/L"ps_6_6"
    ComPtr<IDxcBlob> Compile(const std::wstring& relativePath, const wchar_t* entry, const wchar_t* target,
                             const std::vector<std::wstring>& defines = {});

    const std::wstring& Root() const { return m_root; }

private:
    ComPtr<IDxcUtils> m_utils;
    ComPtr<IDxcCompiler3> m_compiler;
    ComPtr<IDxcIncludeHandler> m_include;
    std::wstring m_root;
};

}  // namespace si
