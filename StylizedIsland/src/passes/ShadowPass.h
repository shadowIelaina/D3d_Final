#pragma once
// CSM 阴影 Pass：3 级级联（每级 2048²），正交包围球拟合 + 纹素对齐。
// 只渲染地形深度；材质/植被的阴影投射在后续里程碑挂到同一条路径上。
#include <DirectXMath.h>

#include "core/D3D12Common.h"
#include "core/DescriptorHeap.h"
#include "render/FrameConstants.h"

namespace si {

class ShaderCompiler;
class Terrain;

class ShadowPass {
public:
    static constexpr uint32_t kCascadeCount = kMaxCascades;
    static constexpr uint32_t kSize = 2048;

    // srvIndex 为阴影数组 SRV 的描述符索引（TerrainPass 的 t2 表项）
    void Create(ID3D12Device* device, ShaderCompiler& compiler, DescriptorHeap& srvHeap, uint32_t srvIndex);
    void Destroy();

    // 计算各级 lightViewProj 与级联距离，写入每帧常量
    void Update(const DirectX::XMMATRIX& invViewProj, const DirectX::XMFLOAT3& cameraPos, float cameraNear,
                float cameraFar, float cameraDistance, const DirectX::XMFLOAT3& sunDir, PerFrameConstants& pfc);

    void Render(ID3D12GraphicsCommandList* list, const Terrain& terrain);

    bool Valid() const { return m_texture != nullptr; }

private:
    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_pso;
    ComPtr<ID3D12Resource> m_texture;
    DescriptorHeap m_dsvHeap;
    DirectX::XMFLOAT4X4 m_matrices[kCascadeCount]{};
    D3D12_VIEWPORT m_viewport{};
    D3D12_RECT m_scissor{};
    bool m_firstRender = true;
};

}  // namespace si
