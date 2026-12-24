#pragma once
// 水面 Pass（M2）：全屏解析海面（无顶点缓冲、无 DSV），
// 采样主深度（t3）与 Ramp LUT（t1）完成遮挡剔除 / 水深分层色 / 白沫 / 菲涅尔 / 焦散混合。
#include "core/D3D12Common.h"
#include "core/DescriptorHeap.h"
#include "render/FrameConstants.h"

namespace si {

class ShaderCompiler;

class WaterPass {
public:
    void Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat);
    void Destroy();

    // srvTableBase = 连续 4 张 SRV 的起始索引：t0=splat, t1=ramp, t2=shadow, t3=depth
    void Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                D3D12_CPU_DESCRIPTOR_HANDLE rtv, uint32_t width, uint32_t height, DescriptorHeap& srvHeap,
                uint32_t srvTableBase);

    bool Valid() const { return m_pso != nullptr; }

private:
    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_pso;
};

}  // namespace si
