#pragma once
// 植被 Pass（M3）：实例化绘制 树 / 灌木 / 草簇 / 岩石 四类资产。
//   · 主通道：与地形相同的根签名（b0 每帧常量 + t0..t2 表 + 静态采样器），
//     复用 TerrainPass 的 SRV 描述符表（t1 = Ramp LUT，t2 = CSM 数组；t0 未用）
//   · 阴影通道：ShadowPass 每个级联里回调 RenderShadow()，只画树/灌木/岩石（草不投影）
#include <DirectXMath.h>

#include "core/D3D12Common.h"
#include "core/DescriptorHeap.h"

namespace si {

class ShaderCompiler;
class Vegetation;

class VegetationPass {
public:
    void Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat);
    void Destroy();

    // 主通道：画到后台缓冲 + 主深度（不清理，接在地形之后）
    void Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                D3D12_CPU_DESCRIPTOR_HANDLE rtv, D3D12_CPU_DESCRIPTOR_HANDLE dsv, const Vegetation& vegetation,
                DescriptorHeap& srvHeap, uint32_t srvTableBase, uint32_t width, uint32_t height);

    // 阴影通道：在 ShadowPass 已绑定的级联 DSV / 视口下追加绘制（不改视口与 DSV）
    void RenderShadow(ID3D12GraphicsCommandList* list, const DirectX::XMMATRIX& lightViewProj,
                      const Vegetation& vegetation);

    bool Valid() const { return m_pso != nullptr; }

private:
    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12RootSignature> m_shadowRootSignature;
    ComPtr<ID3D12PipelineState> m_pso;
    ComPtr<ID3D12PipelineState> m_shadowPso;
};

}  // namespace si
