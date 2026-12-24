#include "passes/CloudPass.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/FrameResources.h"
#include "core/Log.h"
#include "core/RootSignatureBuilder.h"
#include "core/ShaderCompiler.h"

using namespace DirectX;

namespace si {
namespace {

// 7 朵云围绕岛屿远处分布（x, y, z, 半宽米）：固定种子，避免每帧随机导致抖动。
// 高度 200~265m、水平半径 750~950m：从默认机位（眼高≈115m）看仰角约 4°~8°，
// 正好落在默认画面顶部的天空带里（原来的 285~360m 太高，只在更陡的俯视/抬头时才入镜）。
struct CloudSeed {
    float x, y, z, size;
};
constexpr CloudSeed kClouds[] = {
    {-420.0f, 215.0f, -620.0f, 175.0f},  // 默认视角正中偏左，最大一朵
    {-80.0f, 245.0f, -780.0f, 200.0f},   // 正中
    {400.0f, 205.0f, -690.0f, 160.0f},   // 右侧
    {-800.0f, 230.0f, -230.0f, 190.0f},  // 右侧远
    {760.0f, 250.0f, -330.0f, 180.0f},
    {-560.0f, 220.0f, 560.0f, 170.0f},   // 背面三朵，环绕视角时可见
    {560.0f, 238.0f, 640.0f, 195.0f},
};
constexpr uint32_t kCloudCount = static_cast<uint32_t>(sizeof(kClouds) / sizeof(kClouds[0]));
constexpr uint32_t kVerticesPerCloud = 6;

}  // namespace

void CloudPass::Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat) {
    RootSignatureBuilder builder;
    builder.AddRootCbv(0, D3D12_SHADER_VISIBILITY_ALL);
    m_rootSignature = builder.Build(device, L"CloudRootSignature",
                                    D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);

    ComPtr<IDxcBlob> vsBlob = compiler.Compile(L"CloudBillboard.hlsl", L"VSMain", compiler.VsProfile());
    ComPtr<IDxcBlob> psBlob = compiler.Compile(L"CloudBillboard.hlsl", L"PSMain", compiler.PsProfile());

    // 与 CloudVertex 布局一一对应（32 字节）
    D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 2, DXGI_FORMAT_R32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 3, DXGI_FORMAT_R32_FLOAT, 0, 28, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = m_rootSignature.Get();
    pso.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
    pso.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};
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
    // 只做深度测试（被山体/地形遮挡），不写深度
    pso.DepthStencilState.DepthEnable = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    pso.DepthStencilState.StencilEnable = FALSE;
    pso.InputLayout = {layout, _countof(layout)};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1;
    pso.RTVFormats[0] = rtvFormat;
    pso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    pso.SampleDesc.Count = 1;

    SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_pso)), "CreateGraphicsPipelineState(Cloud)");
    LogInfo("云团 Pass 就绪：%u 朵视差 billboard（程序化 puff，无贴图）", kCloudCount);
}

void CloudPass::Destroy() {
    m_pso.Reset();
    m_rootSignature.Reset();
}

D3D12_VERTEX_BUFFER_VIEW CloudPass::BuildBillboards(const XMFLOAT3& cameraPos, float totalSeconds,
                                                    UploadArena& arena) const {
    D3D12_VERTEX_BUFFER_VIEW view{};

    std::vector<CloudVertex> vertices;
    vertices.reserve(kCloudCount * kVerticesPerCloud);

    const XMVECTOR cam = XMVectorSet(cameraPos.x, cameraPos.y, cameraPos.z, 1.0f);
    const XMVECTOR upWorld = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);

    for (uint32_t i = 0; i < kCloudCount; ++i) {
        const CloudSeed& c = kClouds[i];

        // 缓慢顺风漂移，并在 ±1100m 内循环，长时间运行也不会飘走
        float cx = std::fmod(c.x + totalSeconds * 1.0f + 1100.0f, 2200.0f) - 1100.0f;
        const float cy = c.y + std::sin(totalSeconds * 0.12f + static_cast<float>(i) * 1.7f) * 4.0f;
        const float cz = c.z;

        const XMVECTOR center = XMVectorSet(cx, cy, cz, 1.0f);
        const XMVECTOR toCam = XMVectorSubtract(cam, center);
        XMVECTOR right = XMVector3Cross(upWorld, toCam);
        if (XMVectorGetX(XMVector3LengthSq(right)) < 1e-4f) right = XMVectorSet(1.0f, 0.0f, 0.0f, 0.0f);
        right = XMVector3Normalize(right);
        const XMVECTOR up = XMVector3Normalize(XMVector3Cross(toCam, right));

        XMFLOAT3 rightV{};
        XMFLOAT3 upV{};
        XMStoreFloat3(&rightV, right);
        XMStoreFloat3(&upV, up);

        const float halfW = c.size;
        const float halfH = c.size * 0.56f;
        const float dist = XMVectorGetX(XMVector3Length(toCam));
        const float fog = std::clamp((dist - 380.0f) / 620.0f, 0.0f, 1.0f) * 0.35f;
        const float seed = static_cast<float>(i) + 1.0f;

        auto push = [&](float sx, float sy, float u, float v) {
            CloudVertex vert{};
            vert.position = XMFLOAT3(cx + rightV.x * halfW * sx + upV.x * halfH * sy,
                                     cy + rightV.y * halfW * sx + upV.y * halfH * sy,
                                     cz + rightV.z * halfW * sx + upV.z * halfH * sy);
            vert.seed = seed;
            vert.uv = XMFLOAT2(u, v);
            vert.opacity = 1.0f;
            vert.fog = fog;
            vertices.push_back(vert);
        };

        // 两个三角形（uv.v=0 在顶部）：左下 → 右下 → 右上；左下 → 右上 → 左上
        push(-1.0f, -1.0f, 0.0f, 1.0f);  // bl
        push(1.0f, -1.0f, 1.0f, 1.0f);   // br
        push(1.0f, 1.0f, 1.0f, 0.0f);    // tr
        push(-1.0f, -1.0f, 0.0f, 1.0f);  // bl
        push(1.0f, 1.0f, 1.0f, 0.0f);    // tr
        push(-1.0f, 1.0f, 0.0f, 0.0f);   // tl
    }

    const uint64_t bytes = static_cast<uint64_t>(vertices.size()) * sizeof(CloudVertex);
    const D3D12_GPU_VIRTUAL_ADDRESS gpuAddress = arena.Write(vertices.data(), bytes, 16);
    view.BufferLocation = gpuAddress;
    view.SizeInBytes = static_cast<UINT>(bytes);
    view.StrideInBytes = sizeof(CloudVertex);
    return view;
}

void CloudPass::Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                       D3D12_CPU_DESCRIPTOR_HANDLE rtv, D3D12_CPU_DESCRIPTOR_HANDLE dsv,
                       const D3D12_VERTEX_BUFFER_VIEW& vertexBuffer, uint32_t width, uint32_t height) {
    if (!m_pso || vertexBuffer.SizeInBytes == 0) return;

    list->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
    D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
    D3D12_RECT scissor{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);

    list->SetPipelineState(m_pso.Get());
    list->SetGraphicsRootSignature(m_rootSignature.Get());
    list->SetGraphicsRootConstantBufferView(0, frameConstants);
    list->IASetVertexBuffers(0, 1, &vertexBuffer);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list->DrawInstanced(kCloudCount * kVerticesPerCloud, 1, 0, 0);
}

}  // namespace si
