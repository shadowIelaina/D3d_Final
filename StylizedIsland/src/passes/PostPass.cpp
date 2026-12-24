#include "passes/PostPass.h"

#include <algorithm>
#include <cstdio>
#include <cwchar>

#include "core/Log.h"
#include "core/RootSignatureBuilder.h"
#include "core/ShaderCompiler.h"

namespace si {
namespace {
constexpr DXGI_FORMAT kAoFormat = DXGI_FORMAT_R8_UNORM;
}  // namespace

void PostPass::Create(ID3D12Device* device, ShaderCompiler& compiler, DescriptorHeap& srvHeap, uint32_t width,
                      uint32_t height, DXGI_FORMAT backBufferFormat) {
    m_device = device;
    m_srvHeap = &srvHeap;
    m_srvBase = srvHeap.Allocate(kTargetCount);
    m_width = width;
    m_height = height;

    RootSignatureBuilder builder;
    builder.AddRootCbv(0, D3D12_SHADER_VISIBILITY_ALL);
    builder.AddRootConstants(1, 4, D3D12_SHADER_VISIBILITY_PIXEL);  // b1：每 Pass 参数
    builder.AddSrvTable(0, 1, D3D12_SHADER_VISIBILITY_PIXEL);       // t0
    builder.AddSrvTable(1, 1, D3D12_SHADER_VISIBILITY_PIXEL);       // t1
    builder.AddSrvTable(2, 1, D3D12_SHADER_VISIBILITY_PIXEL);       // t2
    builder.AddStaticSampler(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                             D3D12_SHADER_VISIBILITY_PIXEL);
    builder.AddStaticSampler(1, D3D12_FILTER_MIN_MAG_MIP_POINT, D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                             D3D12_SHADER_VISIBILITY_PIXEL);
    m_rootSignature = builder.Build(device, L"PostRootSignature", D3D12_ROOT_SIGNATURE_FLAG_NONE);

    ComPtr<IDxcBlob> vsBlob = compiler.Compile(L"Post.hlsl", L"VSFullscreen", compiler.VsProfile());
    // blendMode：0 = 覆盖写，1 = 加法混合（Bloom 上采样），2 = alpha 混合（描边盖到场景上）
    auto makePso = [&](const wchar_t* entry, DXGI_FORMAT rtvFormat, int blendMode, ComPtr<ID3D12PipelineState>& out,
                       const char* what) {
        ComPtr<IDxcBlob> psBlob = compiler.Compile(L"Post.hlsl", entry, compiler.PsProfile());
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = m_rootSignature.Get();
        pso.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
        pso.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};
        auto& rt = pso.BlendState.RenderTarget[0];
        if (blendMode == 1) {
            rt.BlendEnable = TRUE;
            rt.SrcBlend = D3D12_BLEND_ONE;
            rt.DestBlend = D3D12_BLEND_ONE;
            rt.BlendOp = D3D12_BLEND_OP_ADD;
            rt.SrcBlendAlpha = D3D12_BLEND_ONE;
            rt.DestBlendAlpha = D3D12_BLEND_ONE;
            rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        } else if (blendMode == 2) {
            rt.BlendEnable = TRUE;
            rt.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            rt.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            rt.BlendOp = D3D12_BLEND_OP_ADD;
            rt.SrcBlendAlpha = D3D12_BLEND_ONE;
            rt.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
            rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        }
        pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        pso.SampleMask = UINT_MAX;
        pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pso.RasterizerState.FrontCounterClockwise = FALSE;
        pso.RasterizerState.DepthClipEnable = TRUE;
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
        SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&out)), what);
    };
    makePso(L"PSOutline", kSceneColorFormat, 2, m_psoOutline, "CreateGraphicsPipelineState(Post.Outline)");
    makePso(L"PSTaa", kSceneColorFormat, 0, m_psoTaa, "CreateGraphicsPipelineState(Post.TAA)");
    makePso(L"PSSsao", kAoFormat, 0, m_psoSsao, "CreateGraphicsPipelineState(Post.SSAO)");
    makePso(L"PSSsaoBlur", kAoFormat, 0, m_psoSsaoBlur, "CreateGraphicsPipelineState(Post.SSAOBlur)");
    makePso(L"PSBloomPrefilter", kSceneColorFormat, 0, m_psoPrefilter, "CreateGraphicsPipelineState(Post.Prefilter)");
    makePso(L"PSBloomDown", kSceneColorFormat, 0, m_psoDown, "CreateGraphicsPipelineState(Post.Down)");
    makePso(L"PSBloomUp", kSceneColorFormat, 1, m_psoUp, "CreateGraphicsPipelineState(Post.Up)");
    makePso(L"PSTonemap", backBufferFormat, 0, m_psoTonemap, "CreateGraphicsPipelineState(Post.Tonemap)");

    CreateTargets(width, height);
    LogInfo("后处理 Pass 就绪（HDR 场景缓冲 + 全屏描边 + TAA + SSAO + Bloom 4 级 + ACES 色调映射）");
}

void PostPass::Destroy() {
    DestroyTargets();
    m_psoTonemap.Reset();
    m_psoUp.Reset();
    m_psoDown.Reset();
    m_psoPrefilter.Reset();
    m_psoSsaoBlur.Reset();
    m_psoSsao.Reset();
    m_psoTaa.Reset();
    m_psoOutline.Reset();
    m_rootSignature.Reset();
    m_device = nullptr;
    m_srvHeap = nullptr;
}

void PostPass::CreateTargets(uint32_t width, uint32_t height) {
    m_width = width;
    m_height = height;
    m_rtvHeap.Create(m_device, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kTargetCount, false, L"PostRtvHeap");

    auto create = [&](uint32_t idx, uint32_t w, uint32_t h, DXGI_FORMAT fmt, Target& t, const wchar_t* name,
                      const char* what) {
        const D3D12_RESOURCE_DESC desc = Texture2DDesc(w, h, fmt, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
        SI_CHECK(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                   D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
                                                   IID_PPV_ARGS(&t.res)),
                 what);
        t.res->SetName(name);
        t.state = D3D12_RESOURCE_STATE_RENDER_TARGET;
        t.width = w;
        t.height = h;
        t.rtv = m_rtvHeap.Cpu(idx);
        m_device->CreateRenderTargetView(t.res.Get(), nullptr, t.rtv);

        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = fmt;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MostDetailedMip = 0;
        srv.Texture2D.MipLevels = 1;
        m_device->CreateShaderResourceView(t.res.Get(), &srv, m_srvHeap->Cpu(m_srvBase + idx));
    };

    const uint32_t hw = std::max(1u, (width + 1u) / 2u);
    const uint32_t hh = std::max(1u, (height + 1u) / 2u);
    create(0, width, height, kSceneColorFormat, m_scene, L"PostSceneHDR", "CreateCommittedResource(PostSceneHDR)");
    create(1, hw, hh, kAoFormat, m_ssaoRaw, L"PostSsaoRaw", "CreateCommittedResource(PostSsaoRaw)");
    create(2, hw, hh, kAoFormat, m_ssaoBlur, L"PostSsaoBlur", "CreateCommittedResource(PostSsaoBlur)");
    for (uint32_t i = 0; i < kBloomLevels; ++i) {
        const uint32_t bw = std::max(1u, width >> (i + 1));
        const uint32_t bh = std::max(1u, height >> (i + 1));
        wchar_t name[32];
        std::swprintf(name, 32, L"PostBloom%u", i);
        create(3 + i, bw, bh, kSceneColorFormat, m_bloom[i], name, "CreateCommittedResource(PostBloom)");
    }
    // M5b：TAA 历史乒乓（全分辨率 RGBA16F；rgb = 结果色，a = 归一化视深）
    create(7, width, height, kSceneColorFormat, m_taa[0], L"PostTaa0", "CreateCommittedResource(PostTaa)");
    create(8, width, height, kSceneColorFormat, m_taa[1], L"PostTaa1", "CreateCommittedResource(PostTaa)");
    m_taaRead = 0;
}

void PostPass::DestroyTargets() {
    m_taa[1].res.Reset();
    m_taa[0].res.Reset();
    for (uint32_t i = 0; i < kBloomLevels; ++i) m_bloom[i].res.Reset();
    m_ssaoBlur.res.Reset();
    m_ssaoRaw.res.Reset();
    m_scene.res.Reset();
    m_rtvHeap.Destroy();
}

void PostPass::Resize(uint32_t width, uint32_t height) {
    if (!m_device || (width == m_width && height == m_height)) return;
    DestroyTargets();
    CreateTargets(width, height);
}

void PostPass::Transition(ID3D12GraphicsCommandList* list, Target& t, D3D12_RESOURCE_STATES to) {
    if (t.state == to) return;
    const D3D12_RESOURCE_BARRIER barrier = MakeTransition(t.res.Get(), t.state, to);
    list->ResourceBarrier(1, &barrier);
    t.state = to;
}

void PostPass::Draw(ID3D12GraphicsCommandList* list, ID3D12PipelineState* pso,
                    D3D12_GPU_VIRTUAL_ADDRESS frameConstants, const float post[4], DescriptorHeap& srvHeap,
                    uint32_t srv0, uint32_t srv1, uint32_t srv2, D3D12_CPU_DESCRIPTOR_HANDLE rtv, uint32_t width,
                    uint32_t height) {
    list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
    D3D12_RECT scissor{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);

    ID3D12DescriptorHeap* heaps[] = {srvHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetPipelineState(pso);
    list->SetGraphicsRootSignature(m_rootSignature.Get());
    list->SetGraphicsRootConstantBufferView(0, frameConstants);
    const float zero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    list->SetGraphicsRoot32BitConstants(1, 4, post ? post : zero, 0);
    list->SetGraphicsRootDescriptorTable(2, srvHeap.Gpu(srv0));
    list->SetGraphicsRootDescriptorTable(3, srvHeap.Gpu(srv1));
    list->SetGraphicsRootDescriptorTable(4, srvHeap.Gpu(srv2));
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list->DrawInstanced(3, 1, 0, 0);
}

void PostPass::RenderOutline(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                             DescriptorHeap& srvHeap, uint32_t depthSrvIndex, float strength) {
    if (!m_psoOutline || strength <= 0.001f) return;
    // 场景仍是 RENDER_TARGET：alpha 混合把墨线直接盖到 HDR 场景上，后面的 TAA 会给描边做时间抗锯齿
    Transition(list, m_scene, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const float post[4] = {strength, 0.0f, 0.0f, 0.0f};
    Draw(list, m_psoOutline.Get(), frameConstants, post, srvHeap, depthSrvIndex, depthSrvIndex, depthSrvIndex,
         m_scene.rtv, m_scene.width, m_scene.height);
}

void PostPass::RenderTaa(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                         DescriptorHeap& srvHeap, uint32_t depthSrvIndex, bool resetHistory) {
    if (!m_psoTaa) return;
    Target& readT = m_taa[m_taaRead];
    Target& writeT = m_taa[1 - m_taaRead];

    Transition(list, m_scene, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    Transition(list, readT, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    Transition(list, writeT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const float post[4] = {1.0f / static_cast<float>(m_width), 1.0f / static_cast<float>(m_height),
                           resetHistory ? 0.0f : 1.0f, 0.0f};
    Draw(list, m_psoTaa.Get(), frameConstants, post, srvHeap, m_srvBase + 0, m_srvBase + 7 + m_taaRead,
         depthSrvIndex, writeT.rtv, writeT.width, writeT.height);
    Transition(list, writeT, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    m_taaRead = 1 - m_taaRead;
}

void PostPass::RenderSsao(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                          DescriptorHeap& srvHeap, uint32_t depthSrvIndex) {
    if (!m_psoSsao) return;

    // 1) AO → ssaoRaw（半分辨率）
    Transition(list, m_ssaoRaw, D3D12_RESOURCE_STATE_RENDER_TARGET);
    Draw(list, m_psoSsao.Get(), frameConstants, nullptr, srvHeap, depthSrvIndex, depthSrvIndex, depthSrvIndex,
         m_ssaoRaw.rtv, m_ssaoRaw.width, m_ssaoRaw.height);

    // 2) 深度双边模糊 ssaoRaw → ssaoBlur（半分辨率）
    Transition(list, m_ssaoRaw, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    Transition(list, m_ssaoBlur, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const float blur[4] = {1.0f / static_cast<float>(m_ssaoRaw.width), 1.0f / static_cast<float>(m_ssaoRaw.height),
                           0.0f, 0.0f};
    Draw(list, m_psoSsaoBlur.Get(), frameConstants, blur, srvHeap, m_srvBase + 1, depthSrvIndex, depthSrvIndex,
         m_ssaoBlur.rtv, m_ssaoBlur.width, m_ssaoBlur.height);
    Transition(list, m_ssaoBlur, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}

void PostPass::RenderBloom(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                           DescriptorHeap& srvHeap) {
    if (!m_psoPrefilter) return;

    // 1) 亮部预过滤：TAA 结果（resolved）→ bloom0
    const uint32_t resolved = ResolvedSrvIndex();
    Transition(list, m_taa[m_taaRead], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    Transition(list, m_bloom[0], D3D12_RESOURCE_STATE_RENDER_TARGET);
    // 阈值/软膝按亮度判定：0.82 / 0.14 只让白云、白沫与高光发光，天空底色不参与
    const float pre[4] = {1.0f / static_cast<float>(m_scene.width), 1.0f / static_cast<float>(m_scene.height),
                          0.82f, 0.14f};
    Draw(list, m_psoPrefilter.Get(), frameConstants, pre, srvHeap, resolved, resolved, resolved,
         m_bloom[0].rtv, m_bloom[0].width, m_bloom[0].height);

    // 2) 降采样：bloom[i-1] → bloom[i]
    for (uint32_t i = 1; i < kBloomLevels; ++i) {
        Transition(list, m_bloom[i - 1], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        Transition(list, m_bloom[i], D3D12_RESOURCE_STATE_RENDER_TARGET);
        const float down[4] = {1.0f / static_cast<float>(m_bloom[i - 1].width),
                               1.0f / static_cast<float>(m_bloom[i - 1].height), 0.0f, 0.0f};
        Draw(list, m_psoDown.Get(), frameConstants, down, srvHeap, m_srvBase + 3 + (i - 1), m_srvBase + 3 + (i - 1),
             m_srvBase + 3 + (i - 1), m_bloom[i].rtv, m_bloom[i].width, m_bloom[i].height);
    }

    // 3) 上采样累加：bloom[i] → bloom[i-1]（加法混合，保留上一级自身内容）
    for (int i = static_cast<int>(kBloomLevels) - 1; i >= 1; --i) {
        Transition(list, m_bloom[i], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        Transition(list, m_bloom[i - 1], D3D12_RESOURCE_STATE_RENDER_TARGET);
        const float up[4] = {1.0f / static_cast<float>(m_bloom[i].width),
                             1.0f / static_cast<float>(m_bloom[i].height), 1.0f, 0.0f};
        Draw(list, m_psoUp.Get(), frameConstants, up, srvHeap, m_srvBase + 3 + i, m_srvBase + 3 + i,
             m_srvBase + 3 + i, m_bloom[i - 1].rtv, m_bloom[i - 1].width, m_bloom[i - 1].height);
    }
    Transition(list, m_bloom[0], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}

void PostPass::RenderComposite(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                               DescriptorHeap& srvHeap, D3D12_CPU_DESCRIPTOR_HANDLE backBufferRtv, uint32_t width,
                               uint32_t height) {
    if (!m_psoTonemap) return;
    // t0 = TAA 结果（resolved）, t1 = bloom0, t2 = ssaoBlur
    const uint32_t resolved = ResolvedSrvIndex();
    Draw(list, m_psoTonemap.Get(), frameConstants, nullptr, srvHeap, resolved, m_srvBase + 3, m_srvBase + 2,
         backBufferRtv, width, height);
}

void PostPass::RestoreTargets(ID3D12GraphicsCommandList* list) {
    if (!m_psoTonemap) return;
    Transition(list, m_scene, D3D12_RESOURCE_STATE_RENDER_TARGET);
    Transition(list, m_ssaoRaw, D3D12_RESOURCE_STATE_RENDER_TARGET);
    Transition(list, m_ssaoBlur, D3D12_RESOURCE_STATE_RENDER_TARGET);
    for (uint32_t i = 0; i < kBloomLevels; ++i) Transition(list, m_bloom[i], D3D12_RESOURCE_STATE_RENDER_TARGET);
    Transition(list, m_taa[0], D3D12_RESOURCE_STATE_RENDER_TARGET);
    Transition(list, m_taa[1], D3D12_RESOURCE_STATE_RENDER_TARGET);
}

}  // namespace si
