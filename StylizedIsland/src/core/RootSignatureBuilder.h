#pragma once
// 根签名构造器：把"根参数 + 描述符表 + 静态采样器"序列化成 ID3D12RootSignature
#include <memory>
#include <vector>

#include "core/D3D12Common.h"

namespace si {

class RootSignatureBuilder {
public:
    RootSignatureBuilder& AddRootConstants(uint32_t shaderRegister, uint32_t num32BitValues,
                                           D3D12_SHADER_VISIBILITY visibility, uint32_t space = 0);

    // 根 CBV：直接绑定一个常量缓冲的 GPU 地址（每帧常量首选，省一张描述符表）
    RootSignatureBuilder& AddRootCbv(uint32_t shaderRegister, D3D12_SHADER_VISIBILITY visibility, uint32_t space = 0);

    // 根 SRV：直接绑定一个缓冲的 GPU 地址（结构化缓冲 / 无描述符的数据表，如主角动画表）
    RootSignatureBuilder& AddRootSrv(uint32_t shaderRegister, D3D12_SHADER_VISIBILITY visibility, uint32_t space = 0);

    // 单区间描述符表（SRV: type=SRV, numDescriptors=count）
    RootSignatureBuilder& AddSrvTable(uint32_t shaderRegister, uint32_t count, D3D12_SHADER_VISIBILITY visibility,
                                      uint32_t space = 0);

    RootSignatureBuilder& AddStaticSampler(uint32_t shaderRegister, D3D12_FILTER filter,
                                           D3D12_TEXTURE_ADDRESS_MODE address, D3D12_SHADER_VISIBILITY visibility,
                                           uint32_t space = 0, D3D12_COMPARISON_FUNC comparison = D3D12_COMPARISON_FUNC_ALWAYS);

    ComPtr<ID3D12RootSignature> Build(ID3D12Device* device, const wchar_t* debugName,
                                      D3D12_ROOT_SIGNATURE_FLAGS flags =
                                          D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);

private:
    std::vector<D3D12_ROOT_PARAMETER> m_params;
    std::vector<std::unique_ptr<D3D12_DESCRIPTOR_RANGE[]>> m_rangeStorage;  // 保证 range 地址稳定
    std::vector<D3D12_STATIC_SAMPLER_DESC> m_samplers;
};

}  // namespace si
