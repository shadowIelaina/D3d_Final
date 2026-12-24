#pragma once
// 地形 BasePass：绑定 1 张 SRV 表（splat / ramp / CSM 三张连续描述符）+ 每帧常量
#include "core/D3D12Common.h"
#include "core/DescriptorHeap.h"
#include "render/FrameConstants.h"

namespace si {

class ShaderCompiler;
class Terrain;

class TerrainPass {
public:
    // srvTableBase = 表起始描述符索引：t0=splat, t1=ramp, t2=阴影数组
    void Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat);
    void Destroy();

    void Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                D3D12_CPU_DESCRIPTOR_HANDLE rtv, D3D12_CPU_DESCRIPTOR_HANDLE dsv, const Terrain& terrain,
                DescriptorHeap& srvHeap, uint32_t srvTableBase, uint32_t width, uint32_t height);

    bool Valid() const { return m_pso != nullptr; }

private:
    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_pso;
};

}  // namespace si
