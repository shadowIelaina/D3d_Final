#include "passes/TerrainPass.h"

#include "core/Log.h"
#include "core/RootSignatureBuilder.h"
#include "core/ShaderCompiler.h"
#include "scene/Terrain.h"

namespace si {

void TerrainPass::Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat) {
    RootSignatureBuilder builder;
    builder.AddRootCbv(0, D3D12_SHADER_VISIBILITY_ALL);
    builder.AddSrvTable(0, 3, D3D12_SHADER_VISIBILITY_PIXEL);  // t0 splat / t1 ramp / t2 shadow array
    builder.AddStaticSampler(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_WRAP,
                             D3D12_SHADER_VISIBILITY_PIXEL);
    builder.AddStaticSampler(1, D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT,
                             D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_SHADER_VISIBILITY_PIXEL, 0,
                             D3D12_COMPARISON_FUNC_LESS_EQUAL);
    builder.AddStaticSampler(3, D3D12_FILTER_MIN_MAG_MIP_POINT, D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                             D3D12_SHADER_VISIBILITY_PIXEL);
    m_rootSignature = builder.Build(device, L"TerrainRootSignature",
                                    D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);

    ComPtr<IDxcBlob> vsBlob = compiler.Compile(L"Terrain.hlsl", L"VSMain", compiler.VsProfile());
    ComPtr<IDxcBlob> psBlob = compiler.Compile(L"Terrain.hlsl", L"PSMain", compiler.PsProfile());

    D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = m_rootSignature.Get();
    pso.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
    pso.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;  // 高度场 + 裙边，双面渲染更稳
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

    SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_pso)), "CreateGraphicsPipelineState(Terrain)");
    LogInfo("地形 BasePass 就绪（Cel 光照 + CSM + 风格化高光 + Rim + 雾）");
}

void TerrainPass::Destroy() {
    m_pso.Reset();
    m_rootSignature.Reset();
}

void TerrainPass::Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                         D3D12_CPU_DESCRIPTOR_HANDLE rtv, D3D12_CPU_DESCRIPTOR_HANDLE dsv, const Terrain& terrain,
                         DescriptorHeap& srvHeap, uint32_t srvTableBase, uint32_t width, uint32_t height) {
    if (!m_pso || !terrain.HasGpu()) return;

    list->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
    D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
    D3D12_RECT scissor{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);
    list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

    ID3D12DescriptorHeap* heaps[] = {srvHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetPipelineState(m_pso.Get());
    list->SetGraphicsRootSignature(m_rootSignature.Get());
    list->SetGraphicsRootConstantBufferView(0, frameConstants);
    list->SetGraphicsRootDescriptorTable(1, srvHeap.Gpu(srvTableBase));

    const D3D12_VERTEX_BUFFER_VIEW vb = terrain.VertexView();
    const D3D12_INDEX_BUFFER_VIEW ib = terrain.IndexView();
    list->IASetVertexBuffers(0, 1, &vb);
    list->IASetIndexBuffer(&ib);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list->DrawIndexedInstanced(terrain.IndexCount(), 1, 0, 0, 0);
}

}  // namespace si
