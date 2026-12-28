#include "passes/WaterPass.h"

#include "core/Log.h"
#include "core/RootSignatureBuilder.h"
#include "core/ShaderCompiler.h"

#include <cstring>

namespace si {

void WaterPass::Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat) {
    RootSignatureBuilder builder;
    builder.AddRootCbv(0, D3D12_SHADER_VISIBILITY_ALL);
    builder.AddRootCbv(1, D3D12_SHADER_VISIBILITY_PIXEL);  // A-06：gWake 航迹常量
    builder.AddSrvTable(0, 4, D3D12_SHADER_VISIBILITY_PIXEL);  // t0 splat / t1 ramp / t2 shadow / t3 depth
    builder.AddStaticSampler(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_WRAP,
                             D3D12_SHADER_VISIBILITY_PIXEL);
    // V-25：水面接收阴影 —— 与地形/植被/道具同一套比较采样器（t2 阴影数组 / s1）
    builder.AddStaticSampler(1, D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT,
                             D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_SHADER_VISIBILITY_PIXEL, 0,
                             D3D12_COMPARISON_FUNC_LESS_EQUAL);
    builder.AddStaticSampler(3, D3D12_FILTER_MIN_MAG_MIP_POINT, D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                             D3D12_SHADER_VISIBILITY_PIXEL);
    m_rootSignature = builder.Build(device, L"WaterRootSignature",
                                    D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);

    ComPtr<IDxcBlob> vsBlob = compiler.Compile(L"Water.hlsl", L"VSMain", compiler.VsProfile());
    ComPtr<IDxcBlob> psBlob = compiler.Compile(L"Water.hlsl", L"PSMain", compiler.PsProfile());

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = m_rootSignature.Get();
    pso.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
    pso.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};
    // 与地形/海床做普通 alpha 混合
    pso.BlendState.RenderTarget[0].BlendEnable = TRUE;
    pso.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
    pso.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    pso.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
    pso.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
    pso.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    pso.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.FrontCounterClockwise = FALSE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    // 不绑 DSV：遮挡由着色器读主深度自行判断（同一资源不能同时作为 DSV 与 SRV）
    pso.DepthStencilState.DepthEnable = FALSE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    pso.DepthStencilState.StencilEnable = FALSE;
    pso.InputLayout = {};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1;
    pso.RTVFormats[0] = rtvFormat;
    pso.DSVFormat = DXGI_FORMAT_UNKNOWN;
    pso.SampleDesc.Count = 1;

    SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_pso)), "CreateGraphicsPipelineState(Water)");

    // A-06：航迹常量 UPLOAD 堆缓冲（3 帧环形槽位，常驻映射，CPU 写 / GPU 读不同槽位无冲突）
    {
        const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_UPLOAD);
        const D3D12_RESOURCE_DESC desc = BufferDesc(kWakeSlotStride * kWakeSlots);
        SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                 D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                 IID_PPV_ARGS(&m_wakeCB)),
                 "CreateCommittedResource(WakeCB)");
        D3D12_RANGE noRead{0, 0};
        SI_CHECK(m_wakeCB->Map(0, &noRead, reinterpret_cast<void**>(&m_wakeMapped)), "Map(WakeCB)");
        std::memset(m_wakeMapped, 0, kWakeSlotStride * kWakeSlots);
        m_wakeFrameCounter = 0;
    }

    LogInfo("水面 Pass 就绪（深度分层色 + 白沫 + 双层法线 + 菲涅尔 + 高光 + 航迹 b1 + V-25 阴影）");
}

void WaterPass::Destroy() {
    if (m_wakeCB && m_wakeMapped) {
        D3D12_RANGE noWrite{0, 0};
        m_wakeCB->Unmap(0, &noWrite);
        m_wakeMapped = nullptr;
    }
    m_wakeCB.Reset();
    m_pso.Reset();
    m_rootSignature.Reset();
}

void WaterPass::UpdateWake(const WakeConstantsCB& wake) {
    if (!m_wakeMapped) return;
    const uint32_t slot = m_wakeFrameCounter % kWakeSlots;
    std::memcpy(m_wakeMapped + slot * kWakeSlotStride, &wake, sizeof(WakeConstantsCB));
    ++m_wakeFrameCounter;
}

void WaterPass::Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                       D3D12_CPU_DESCRIPTOR_HANDLE rtv, uint32_t width, uint32_t height, DescriptorHeap& srvHeap,
                       uint32_t srvTableBase) {
    if (!m_pso) return;

    list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
    D3D12_RECT scissor{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);

    ID3D12DescriptorHeap* heaps[] = {srvHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetPipelineState(m_pso.Get());
    list->SetGraphicsRootSignature(m_rootSignature.Get());
    list->SetGraphicsRootConstantBufferView(0, frameConstants);
    // 根参数按添加顺序编号：param0 = b0 每帧常量, param1 = b1 航迹常量, param2 = SRV 表
    // A-06 修复：SRV 表原来错绑在 param1（那里现在是 b1 CBV），导致 GPU 首帧即挂/白屏
    if (m_wakeCB) {
        const uint32_t slot = (m_wakeFrameCounter + kWakeSlots - 1) % kWakeSlots;
        list->SetGraphicsRootConstantBufferView(1, m_wakeCB->GetGPUVirtualAddress() + slot * kWakeSlotStride);
    }
    list->SetGraphicsRootDescriptorTable(2, srvHeap.Gpu(srvTableBase));
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list->DrawInstanced(3, 1, 0, 0);
}

}  // namespace si
