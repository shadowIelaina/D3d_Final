#include "core/ShaderCompiler.h"

#include <filesystem>
#include <fstream>

#include "core/Log.h"

namespace si {
namespace {
// 宽字符串窄化（只用于日志与错误信息，非 ASCII 用 '?' 代替）
std::string Narrow(const std::wstring& w) {
    std::string s;
    s.reserve(w.size());
    for (wchar_t c : w) s += (c < 0x80) ? static_cast<char>(c) : '?';
    return s;
}
}  // namespace

void ShaderCompiler::Create(const std::wstring& shaderRoot) {
    m_root = shaderRoot;

    // dxcompiler.dll 会被 build.ps1 拷到 exe 旁；此处只是加载 COM 组件
    HRESULT hr = DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(&m_utils));
    if (FAILED(hr)) {
        throw std::runtime_error("DxcCreateInstance(IDxcUtils) 失败：请确认 dxcompiler.dll 在 exe 目录下");
    }
    SI_CHECK(DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&m_compiler)), "DxcCreateInstance(IDxcCompiler3)");
    SI_CHECK(m_utils->CreateDefaultIncludeHandler(&m_include), "CreateDefaultIncludeHandler");

    if (!std::filesystem::exists(m_root)) {
        throw std::runtime_error("着色器根目录不存在: " + Narrow(m_root));
    }
    LogInfo("DXC 就绪，着色器根目录: %ls", m_root.c_str());
}

void ShaderCompiler::Destroy() {
    m_include.Reset();
    m_compiler.Reset();
    m_utils.Reset();
}

void ShaderCompiler::SetDeviceProfiles(const wchar_t* vsProfile, const wchar_t* psProfile) {
    if (vsProfile) m_vsProfile = vsProfile;
    if (psProfile) m_psProfile = psProfile;
}

ComPtr<IDxcBlob> ShaderCompiler::Compile(const std::wstring& relativePath, const wchar_t* entry,
                                         const wchar_t* target, const std::vector<std::wstring>& defines) {
    const std::filesystem::path fullPath = std::filesystem::path(m_root) / relativePath;
    std::ifstream file(fullPath, std::ios::binary | std::ios::ate);
    if (!file) {
        throw std::runtime_error("找不到着色器文件: " + fullPath.string());
    }
    const std::streamsize size = file.tellg();
    file.seekg(0, std::ios::beg);
    std::vector<char> source(static_cast<size_t>(size));
    if (!file.read(source.data(), size)) {
        throw std::runtime_error("读取着色器失败: " + fullPath.string());
    }

    // 参数表：显式 -T/-E（DXC3 的位置参数含义与 CLI 不同，必须写全）
    std::vector<std::wstring> defineStorage;
    defineStorage.reserve(defines.size());
    for (const std::wstring& d : defines) defineStorage.push_back(d);

    // 对齐设备能力：无论调用方写 vs_6_6 还是 vs_6_5，vs_/ps_ 一律落到设备实际支持的 profile，
    // 避免高于设备最高 SM 的 DXIL 让 CreateGraphicsPipelineState 返回 E_INVALIDARG。
    std::wstring resolvedTarget = target ? target : L"";
    if (resolvedTarget.rfind(L"vs_", 0) == 0) {
        resolvedTarget = m_vsProfile;
    } else if (resolvedTarget.rfind(L"ps_", 0) == 0) {
        resolvedTarget = m_psProfile;
    }

    std::vector<LPCWSTR> args;
    args.reserve(10 + defineStorage.size());
    args.push_back(L"-T");
    args.push_back(resolvedTarget.c_str());
    args.push_back(L"-E");
    args.push_back(entry);
    args.push_back(L"-I");
    args.push_back(m_root.c_str());
    args.push_back(L"-O3");
    for (const std::wstring& d : defineStorage) args.push_back(d.c_str());

    DxcBuffer buffer{};
    buffer.Ptr = source.data();
    buffer.Size = source.size();
    buffer.Encoding = DXC_CP_UTF8;

    ComPtr<IDxcResult> result;
    const HRESULT hr = m_compiler->Compile(&buffer, args.data(), static_cast<UINT32>(args.size()), m_include.Get(),
                                           IID_PPV_ARGS(&result));
    if (FAILED(hr)) {
        throw std::runtime_error("DXC 编译调用失败: " + fullPath.string() + " (" + HrName(hr) + ")");
    }

    HRESULT status = S_OK;
    SI_CHECK(result->GetStatus(&status), "IDxcResult::GetStatus");

    ComPtr<IDxcBlobUtf8> errors;
    result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errors), nullptr);
    const bool hasErrors = errors && errors->GetStringLength() > 0;
    if (hasErrors) {
        LogWarn("DXC 诊断 [%ls %ls]:\n%s", relativePath.c_str(), entry, errors->GetStringPointer());
    }
    if (FAILED(status)) {
        std::string msg = "着色器编译失败: ";
        msg += Narrow(relativePath);
        msg += " / ";
        msg += Narrow(entry);
        if (hasErrors) {
            msg += "\n";
            msg += errors->GetStringPointer();
        }
        throw std::runtime_error(msg);
    }

    ComPtr<IDxcBlob> code;
    SI_CHECK(result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&code), nullptr), "IDxcResult::GetOutput(OBJECT)");
    if (!code || code->GetBufferSize() == 0) {
        throw std::runtime_error("DXC 输出为空: " + fullPath.string());
    }
    return code;
}

}  // namespace si
