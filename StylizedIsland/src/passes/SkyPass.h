#pragma once
// 天空 Pass：全屏三角形输出解析天空渐变 + 太阳盘（无顶点缓冲、无深度）
#include "core/D3D12Common.h"
#include "render/FrameConstants.h"

namespace si {

class ShaderCompiler;

class SkyPass {
public:
    void Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat);
    void Destroy();

    void Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                D3D12_CPU_DESCRIPTOR_HANDLE rtv, uint32_t width, uint32_t height);

    bool Valid() const { return m_pso != nullptr; }

private:
    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_pso;
};

}  // namespace si
