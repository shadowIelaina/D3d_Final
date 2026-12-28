#pragma once
// 道具 Pass（M4）：实例化绘制 M4 道具（主通道 + 接触阴影 + 细描边），并在 ShadowPass 的级联里追加投影。
//   · 主通道根签名与 TerrainPass / VegetationPass 相同（b0 每帧常量 + t0..t2 SRV 表 + 静态采样器），
//     复用 TerrainPass 的 SRV 描述符表（t1 = Ramp LUT，t2 = CSM 数组）
//   · 接触阴影：半透明贴地暗斑（alpha 混合、不写深度），在道具网格之前画
//   · 描边：inverted-hull（CULL_FRONT + 不写深度），实例 outline=0 的道具不参与
#include <DirectXMath.h>

#include "core/D3D12Common.h"
#include "core/DescriptorHeap.h"

namespace si {

class ShaderCompiler;
class Props;

class PropPass {
public:
    void Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat);
    void Destroy();

    // 主通道：画到后台缓冲 + 主深度（不清理，接在植被之后）
    void Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                D3D12_CPU_DESCRIPTOR_HANDLE rtv, D3D12_CPU_DESCRIPTOR_HANDLE dsv, const Props& props,
                DescriptorHeap& srvHeap, uint32_t srvTableBase, uint32_t width, uint32_t height, bool drawOutline);

    // 阴影通道：在 ShadowPass 已绑定的级联 DSV / 视口下追加绘制（不改视口与 DSV）
    void RenderShadow(ID3D12GraphicsCommandList* list, const DirectX::XMMATRIX& lightViewProj, const Props& props);

    bool Valid() const { return m_pso != nullptr; }

private:
    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12RootSignature> m_shadowRootSignature;
    ComPtr<ID3D12PipelineState> m_pso;
    // P1.5 H-04/H-05：主角专用 PSO（同一套根签名与输入布局，VS 换成查逐帧动画表的入口）
    ComPtr<ID3D12PipelineState> m_heroPso;
    ComPtr<ID3D12PipelineState> m_heroOutlinePso;
    ComPtr<ID3D12PipelineState> m_heroShadowPso;
    ComPtr<ID3D12PipelineState> m_outlinePso;
    ComPtr<ID3D12PipelineState> m_contactPso;
    ComPtr<ID3D12PipelineState> m_shadowPso;
};

}  // namespace si
