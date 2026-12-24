#include "passes/VegetationPass.h"

#include "core/Log.h"
#include "core/RootSignatureBuilder.h"
#include "core/ShaderCompiler.h"
#include "scene/Vegetation.h"

using namespace DirectX;

namespace si {

void VegetationPass::Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat) {
    // ── 主通道根签名：与 TerrainPass 完全一致（共用它的 SRV 表） ──
    {
        RootSignatureBuilder builder;
        builder.AddRootCbv(0, D3D12_SHADER_VISIBILITY_ALL);
        builder.AddSrvTable(0, 3, D3D12_SHADER_VISIBILITY_PIXEL);  // t0(未用) / t1 ramp / t2 shadow array
        builder.AddStaticSampler(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_WRAP,
                                 D3D12_SHADER_VISIBILITY_PIXEL);
        builder.AddStaticSampler(1, D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT,
                                 D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_SHADER_VISIBILITY_PIXEL, 0,
                                 D3D12_COMPARISON_FUNC_LESS_EQUAL);
        builder.AddStaticSampler(3, D3D12_FILTER_MIN_MAG_MIP_POINT, D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                                 D3D12_SHADER_VISIBILITY_PIXEL);
        m_rootSignature = builder.Build(device, L"VegetationRootSignature",
                                        D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);
    }

    ComPtr<IDxcBlob> vsBlob = compiler.Compile(L"Vegetation.hlsl", L"VSMain", compiler.VsProfile());
    ComPtr<IDxcBlob> psBlob = compiler.Compile(L"Vegetation.hlsl", L"PSMain", compiler.PsProfile());

    // 槽 0：VegVertex（48B）；槽 1：VegetationInstance（48B，PER_INSTANCE_DATA）
    D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 40, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"INSTPOS", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTYAW", 0, DXGI_FORMAT_R32_FLOAT, 1, 12, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTSCALE", 0, DXGI_FORMAT_R32_FLOAT, 1, 16, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTSWAY", 0, DXGI_FORMAT_R32_FLOAT, 1, 20, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTTINT", 0, DXGI_FORMAT_R32_FLOAT, 1, 24, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTKIND", 0, DXGI_FORMAT_R32_FLOAT, 1, 28, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTWIND", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = m_rootSignature.Get();
    pso.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
    pso.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    // 手写单株网格的绕序在无实机预览时不保证，统一双面渲染更稳（法线在片元按正反面翻转）
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.FrontCounterClockwise = FALSE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    pso.DepthStencilState.DepthEnable = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    pso.DepthStencilState.StencilEnable = FALSE;
    pso.InputLayout = {layout, _countof(layout)};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1;
    pso.RTVFormats[0] = rtvFormat;
    pso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    pso.SampleDesc.Count = 1;

    SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_pso)), "CreateGraphicsPipelineState(Vegetation)");

    // ── 阴影通道：与 ShadowPass 相同的根常量布局，VS 用 ShadowDepth.hlsl 的实例化入口 ──
    {
        RootSignatureBuilder builder;
        builder.AddRootConstants(0, 16, D3D12_SHADER_VISIBILITY_VERTEX);
        m_shadowRootSignature = builder.Build(device, L"VegetationShadowRootSignature",
                                              D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);
    }

    ComPtr<IDxcBlob> shadowVs = compiler.Compile(L"ShadowDepth.hlsl", L"VSMainInstanced", compiler.VsProfile());
    D3D12_INPUT_ELEMENT_DESC shadowLayout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"INSTPOS", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTYAW", 0, DXGI_FORMAT_R32_FLOAT, 1, 12, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTSCALE", 0, DXGI_FORMAT_R32_FLOAT, 1, 16, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC spso{};
    spso.pRootSignature = m_shadowRootSignature.Get();
    spso.VS = {shadowVs->GetBufferPointer(), shadowVs->GetBufferSize()};
    spso.PS = {};
    spso.BlendState.RenderTarget[0].RenderTargetWriteMask = 0;
    spso.SampleMask = UINT_MAX;
    spso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    spso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    spso.RasterizerState.FrontCounterClockwise = FALSE;
    spso.RasterizerState.DepthClipEnable = TRUE;
    // 与地形阴影相同深度偏置，避免植被表面自阴影（acne）
    spso.RasterizerState.DepthBias = 1200;
    spso.RasterizerState.SlopeScaledDepthBias = 1.8f;
    spso.RasterizerState.DepthBiasClamp = 0.0f;
    spso.DepthStencilState.DepthEnable = TRUE;
    spso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    spso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    spso.DepthStencilState.StencilEnable = FALSE;
    spso.InputLayout = {shadowLayout, _countof(shadowLayout)};
    spso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    spso.NumRenderTargets = 0;
    spso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    spso.SampleDesc.Count = 1;

    SI_CHECK(device->CreateGraphicsPipelineState(&spso, IID_PPV_ARGS(&m_shadowPso)),
             "CreateGraphicsPipelineState(VegetationShadow)");

    LogInfo("植被 Pass 就绪（实例化 + 风场 + 双面草光照；阴影含树/灌木/岩石）");
}

void VegetationPass::Destroy() {
    m_shadowPso.Reset();
    m_pso.Reset();
    m_shadowRootSignature.Reset();
    m_rootSignature.Reset();
}

void VegetationPass::Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                            D3D12_CPU_DESCRIPTOR_HANDLE rtv, D3D12_CPU_DESCRIPTOR_HANDLE dsv,
                            const Vegetation& vegetation, DescriptorHeap& srvHeap, uint32_t srvTableBase,
                            uint32_t width, uint32_t height) {
    if (!m_pso || !vegetation.HasGpu()) return;

    // 不清理深度：接在地形之后，与地形共享主深度缓冲
    list->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
    D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
    D3D12_RECT scissor{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);

    ID3D12DescriptorHeap* heaps[] = {srvHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetPipelineState(m_pso.Get());
    list->SetGraphicsRootSignature(m_rootSignature.Get());
    list->SetGraphicsRootConstantBufferView(0, frameConstants);
    list->SetGraphicsRootDescriptorTable(1, srvHeap.Gpu(srvTableBase));
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    for (uint32_t k = 0; k < Vegetation::kKindCount; ++k) {
        const VegDrawData& d = vegetation.Draw(static_cast<VegKind>(k));
        if (d.indexCount == 0 || d.instanceCount == 0) continue;
        const D3D12_VERTEX_BUFFER_VIEW vbs[2] = {d.meshVb, d.instanceVb};
        list->IASetVertexBuffers(0, 2, vbs);
        list->IASetIndexBuffer(&d.meshIb);
        list->DrawIndexedInstanced(d.indexCount, d.instanceCount, 0, 0, 0);
    }
}

void VegetationPass::RenderShadow(ID3D12GraphicsCommandList* list, const XMMATRIX& lightViewProj,
                                  const Vegetation& vegetation) {
    if (!m_shadowPso || !vegetation.HasGpu()) return;

    XMFLOAT4X4 mat{};
    XMStoreFloat4x4(&mat, lightViewProj);

    list->SetPipelineState(m_shadowPso.Get());
    list->SetGraphicsRootSignature(m_shadowRootSignature.Get());
    list->SetGraphicsRoot32BitConstants(0, 16, &mat._11, 0);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // 草簇不投影（2 万簇 × 3 级联代价高且几乎不可见）
    const VegKind shadowKinds[] = {VegKind::Tree, VegKind::Bush, VegKind::Rock};
    for (VegKind kind : shadowKinds) {
        const VegDrawData& d = vegetation.Draw(kind);
        if (d.indexCount == 0 || d.instanceCount == 0) continue;
        const D3D12_VERTEX_BUFFER_VIEW vbs[2] = {d.meshVb, d.instanceVb};
        list->IASetVertexBuffers(0, 2, vbs);
        list->IASetIndexBuffer(&d.meshIb);
        list->DrawIndexedInstanced(d.indexCount, d.instanceCount, 0, 0, 0);
    }
}

}  // namespace si
