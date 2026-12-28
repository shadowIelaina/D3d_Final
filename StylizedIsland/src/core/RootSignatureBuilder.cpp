#include "core/RootSignatureBuilder.h"

#include "core/Log.h"

namespace si {

RootSignatureBuilder& RootSignatureBuilder::AddRootConstants(uint32_t shaderRegister, uint32_t num32BitValues,
                                                             D3D12_SHADER_VISIBILITY visibility, uint32_t space) {
    D3D12_ROOT_PARAMETER p{};
    p.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    p.ShaderVisibility = visibility;
    p.Constants.ShaderRegister = shaderRegister;
    p.Constants.RegisterSpace = space;
    p.Constants.Num32BitValues = num32BitValues;
    m_params.push_back(p);
    return *this;
}

RootSignatureBuilder& RootSignatureBuilder::AddRootCbv(uint32_t shaderRegister,
                                                       D3D12_SHADER_VISIBILITY visibility, uint32_t space) {
    D3D12_ROOT_PARAMETER p{};
    p.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    p.ShaderVisibility = visibility;
    p.Descriptor.ShaderRegister = shaderRegister;
    p.Descriptor.RegisterSpace = space;
    m_params.push_back(p);
    return *this;
}

RootSignatureBuilder& RootSignatureBuilder::AddRootSrv(uint32_t shaderRegister,
                                                       D3D12_SHADER_VISIBILITY visibility, uint32_t space) {
    D3D12_ROOT_PARAMETER p{};
    p.ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    p.ShaderVisibility = visibility;
    p.Descriptor.ShaderRegister = shaderRegister;
    p.Descriptor.RegisterSpace = space;
    m_params.push_back(p);
    return *this;
}

RootSignatureBuilder& RootSignatureBuilder::AddSrvTable(uint32_t shaderRegister, uint32_t count,
                                                        D3D12_SHADER_VISIBILITY visibility, uint32_t space) {
    auto ranges = std::make_unique<D3D12_DESCRIPTOR_RANGE[]>(1);
    ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[0].NumDescriptors = count;
    ranges[0].BaseShaderRegister = shaderRegister;
    ranges[0].RegisterSpace = space;
    ranges[0].OffsetInDescriptorsFromTableStart = 0;

    D3D12_ROOT_PARAMETER p{};
    p.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    p.ShaderVisibility = visibility;
    p.DescriptorTable.NumDescriptorRanges = 1;
    p.DescriptorTable.pDescriptorRanges = ranges.get();

    m_params.push_back(p);
    m_rangeStorage.push_back(std::move(ranges));
    return *this;
}

RootSignatureBuilder& RootSignatureBuilder::AddStaticSampler(uint32_t shaderRegister, D3D12_FILTER filter,
                                                             D3D12_TEXTURE_ADDRESS_MODE address,
                                                             D3D12_SHADER_VISIBILITY visibility, uint32_t space,
                                                             D3D12_COMPARISON_FUNC comparison) {
    D3D12_STATIC_SAMPLER_DESC s{};
    s.Filter = filter;
    s.AddressU = address;
    s.AddressV = address;
    s.AddressW = address;
    s.MipLODBias = 0.0f;
    s.MaxAnisotropy = 1;
    s.ComparisonFunc = comparison;
    s.BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
    s.MinLOD = 0.0f;
    s.MaxLOD = D3D12_FLOAT32_MAX;
    s.ShaderRegister = shaderRegister;
    s.RegisterSpace = space;
    s.ShaderVisibility = visibility;
    m_samplers.push_back(s);
    return *this;
}

ComPtr<ID3D12RootSignature> RootSignatureBuilder::Build(ID3D12Device* device, const wchar_t* debugName,
                                                        D3D12_ROOT_SIGNATURE_FLAGS flags) {
    // 使用 1.0 版本（兼容性最好，静态采样器与描述符表均支持）
    D3D12_VERSIONED_ROOT_SIGNATURE_DESC versioned{};
    versioned.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
    versioned.Desc_1_0.NumParameters = static_cast<UINT>(m_params.size());
    versioned.Desc_1_0.pParameters = m_params.empty() ? nullptr : m_params.data();
    versioned.Desc_1_0.NumStaticSamplers = static_cast<UINT>(m_samplers.size());
    versioned.Desc_1_0.pStaticSamplers = m_samplers.empty() ? nullptr : m_samplers.data();
    versioned.Desc_1_0.Flags = flags;

    ComPtr<ID3DBlob> blob;
    ComPtr<ID3DBlob> errors;
    HRESULT hr = D3D12SerializeVersionedRootSignature(&versioned, &blob, &errors);
    if (FAILED(hr)) {
        std::string msg = "D3D12SerializeVersionedRootSignature 失败";
        if (errors) msg += std::string(": ") + static_cast<const char*>(errors->GetBufferPointer());
        throw std::runtime_error(msg);
    }

    ComPtr<ID3D12RootSignature> rs;
    SI_CHECK(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rs)),
             "CreateRootSignature");
    if (debugName) rs->SetName(debugName);
    return rs;
}

}  // namespace si
