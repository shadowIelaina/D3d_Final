#pragma once
// 云团 Pass（M2）：5 朵相机朝向的蓬松云团（每朵 6 顶点，每帧写入上传竞技场），
// 竖直 billboard 贴合相机方向，按深度测试被山体遮挡；形状由噪声片元生成，不用贴图。
#include <DirectXMath.h>

#include "core/D3D12Common.h"

namespace si {

class ShaderCompiler;
struct UploadArena;

// 32 字节/顶点：位置 12 + seed 4 + uv 8 + opacity 4 + fog 4
struct CloudVertex {
    DirectX::XMFLOAT3 position;
    float seed;
    DirectX::XMFLOAT2 uv;
    float opacity;
    float fog;
};

class CloudPass {
public:
    void Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat);
    void Destroy();

    // 按当前相机与时间生成 5 朵云团 quad 并写进本帧上传竞技场，返回顶点缓冲视图
    D3D12_VERTEX_BUFFER_VIEW BuildBillboards(const DirectX::XMFLOAT3& cameraPos, float totalSeconds,
                                             UploadArena& arena) const;

    void Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                D3D12_CPU_DESCRIPTOR_HANDLE rtv, D3D12_CPU_DESCRIPTOR_HANDLE dsv,
                const D3D12_VERTEX_BUFFER_VIEW& vertexBuffer, uint32_t width, uint32_t height);

    bool Valid() const { return m_pso != nullptr; }

private:
    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_pso;
};

}  // namespace si
