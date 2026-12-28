#pragma once
// CSM 阴影 Pass：kCascadeCount 级级联（每级 kSize²），正交包围球拟合 + 纹素对齐。
// V-21：级联数（kMaxCascades）与阴影图边长（kSize）是编译期配置，改这里即可对比 3/4 级与 2048²/4096²。
// 着色器侧的级联混合带宽度在 StylizedLighting.hlsl 的 SI_CASCADE_BLEND（0 = 关闭）。
// 渲染地形深度；M3 起在同一级联里追加绘制植被（树/灌木/岩石），M4 再追加道具的实例化深度。
#include <DirectXMath.h>

#include "core/D3D12Common.h"
#include "core/DescriptorHeap.h"
#include "render/FrameConstants.h"

namespace si {

class PropPass;
class Props;
class ShaderCompiler;
class Terrain;
class Vegetation;
class VegetationPass;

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

    // vegetationPass / propPass 可为空指针（仅画地形）
    void Render(ID3D12GraphicsCommandList* list, const Terrain& terrain, const Vegetation& vegetation,
                VegetationPass* vegetationPass, const Props& props, PropPass* propPass);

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
