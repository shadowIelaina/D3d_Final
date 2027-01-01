#include "passes/ShadowPass.h"

#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "core/RootSignatureBuilder.h"
#include "core/ShaderCompiler.h"
#include "passes/PropPass.h"
#include "passes/VegetationPass.h"
#include "scene/Props.h"
#include "scene/Terrain.h"
#include "scene/Vegetation.h"

using namespace DirectX;

namespace si {

void ShadowPass::Create(ID3D12Device* device, ShaderCompiler& compiler, DescriptorHeap& srvHeap, uint32_t srvIndex) {
    // ── 深度纹理数组（3 级级联） ──
    D3D12_RESOURCE_DESC desc =
        Texture2DDesc(kSize, kSize, DXGI_FORMAT_D32_FLOAT, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
    desc.DepthOrArraySize = static_cast<UINT16>(kCascadeCount);

    D3D12_CLEAR_VALUE clear{};
    clear.Format = DXGI_FORMAT_D32_FLOAT;
    clear.DepthStencil.Depth = 1.0f;
    clear.DepthStencil.Stencil = 0;

    const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
    SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                             D3D12_RESOURCE_STATE_DEPTH_WRITE, &clear, IID_PPV_ARGS(&m_texture)),
             "CreateCommittedResource(ShadowMap)");
    m_texture->SetName(L"CsmShadowMap");

    m_dsvHeap.Create(device, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, kCascadeCount, false, L"CsmDsvHeap");
    for (uint32_t i = 0; i < kCascadeCount; ++i) {
        D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format = DXGI_FORMAT_D32_FLOAT;
        dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
        dsv.Flags = D3D12_DSV_FLAG_NONE;
        dsv.Texture2DArray.MipSlice = 0;
        dsv.Texture2DArray.FirstArraySlice = i;
        dsv.Texture2DArray.ArraySize = 1;
        device->CreateDepthStencilView(m_texture.Get(), &dsv, m_dsvHeap.Cpu(i));
    }

    // 单个 SRV 覆盖整张数组（着色器按 Texture2DArray 采样，第三分量选级联）
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R32_FLOAT;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2DArray.MostDetailedMip = 0;
        srv.Texture2DArray.MipLevels = 1;
        srv.Texture2DArray.FirstArraySlice = 0;
        srv.Texture2DArray.ArraySize = kCascadeCount;
        srv.Texture2DArray.PlaneSlice = 0;
        srv.Texture2DArray.ResourceMinLODClamp = 0.0f;
        device->CreateShaderResourceView(m_texture.Get(), &srv, srvHeap.Cpu(srvIndex));
    }

    // ── 管线：只有 VS，无 RTV ──
    RootSignatureBuilder builder;
    builder.AddRootConstants(0, 16, D3D12_SHADER_VISIBILITY_VERTEX);
    m_rootSignature = builder.Build(device, L"ShadowRootSignature",
                                    D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);

    ComPtr<IDxcBlob> vsBlob = compiler.Compile(L"ShadowDepth.hlsl", L"VSMain", compiler.VsProfile());

    D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = m_rootSignature.Get();
    pso.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
    pso.PS = {};
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = 0;
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;  // 地形为开放曲面，双面渲染更稳
    pso.RasterizerState.FrontCounterClockwise = FALSE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    // V-27：rake 斜率相关的 acne 仍由硬件斜率偏置兜住（V-20~V-25 一直用这组值，实测无 acne）；
    // 接收端再叠加「按纹素世界尺寸 × tanθ 推导」的深度 bias 与法线偏移（见 StylizedLighting.hlsl），
    // 从而把近距离的浮空（旧法线偏移 50~70 mm ≈ 十几到几十个纹素）压回几个毫米。
    pso.RasterizerState.DepthBias = 1200;
    pso.RasterizerState.SlopeScaledDepthBias = 1.8f;
    pso.RasterizerState.DepthBiasClamp = 0.0f;
    pso.DepthStencilState.DepthEnable = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    pso.DepthStencilState.StencilEnable = FALSE;
    pso.InputLayout = {layout, _countof(layout)};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 0;
    pso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    pso.SampleDesc.Count = 1;

    SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_pso)), "CreateGraphicsPipelineState(Shadow)");

    m_viewport = {0.0f, 0.0f, static_cast<float>(kSize), static_cast<float>(kSize), 0.0f, 1.0f};
    m_scissor = {0, 0, static_cast<LONG>(kSize), static_cast<LONG>(kSize)};
    m_firstRender = true;

    LogInfo("CSM 阴影 Pass 就绪：%u 级 × %u²", kCascadeCount, kSize);
}

void ShadowPass::Destroy() {
    m_pso.Reset();
    m_rootSignature.Reset();
    m_texture.Reset();
    m_dsvHeap.Destroy();
    m_firstRender = true;
}

void ShadowPass::Update(const XMMATRIX& invViewProj, const XMFLOAT3& cameraPos, float cameraNear, float cameraFar,
                        float cameraDistance, const XMFLOAT3& sunDir, PerFrameConstants& pfc) {
    // 批次9：太阳阴影改为「世界锚定」——整座岛一块固定正交盒，**不再跟随相机/玩家**：
    //   之前的级联随视锥每帧移动（阴影覆盖块/明暗边界总贴在玩家周围一块并随人移动，走哪跟哪）；
    //   现在阴影投在世界固定位置（世界原点纹素对齐、矩阵恒定），玩家怎么移动阴影都不动，
    //   只随慢速昼夜循环的太阳方位/高度自然变化。三级联共用同一世界盒（着色器按级取用结果一致）。
    (void)invViewProj;
    (void)cameraPos;
    (void)cameraNear;
    (void)cameraFar;
    (void)cameraDistance;
    static constexpr float kSplitRatios[kCascadeCount] = {0.35f, 0.85f, 2.20f};
    static constexpr float kSplitFarLimit[kCascadeCount] = {0.50f, 0.75f, 0.95f};
    float splits[kCascadeCount]{};
    float texelWorld[kCascadeCount]{};
    for (uint32_t c = 0; c < kCascadeCount; ++c) {
        splits[c] = std::clamp(cameraDistance * kSplitRatios[c], cameraNear + static_cast<float>(c + 1),
                               cameraFar * kSplitFarLimit[c]);
    }

    const XMVECTOR sun = XMVector3Normalize(XMVectorSet(sunDir.x, sunDir.y, sunDir.z, 0.0f));
    const float sunY = XMVectorGetY(sun);
    const XMVECTOR up = (std::fabs(sunY) > 0.95f) ? XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f) : XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);

    // 批次10：静态阴影盒收紧到「可玩主线包围盒」（x -45..15 / z -25..150 / y 0..60），
    //   不再覆盖整座岛外海：纹素尺寸 0.174 → 0.098 m（细 1.8 倍，消除大纹素自阴影发黑/发糊）。
    const XMVECTOR center = XMVectorSet(-14.0f, 25.0f, 62.0f, 1.0f);
    constexpr float kRadius = 100.0f;

    for (uint32_t c = 0; c < kCascadeCount; ++c) {
        const XMVECTOR lightEye = center - sun * (kRadius * 2.0f + 50.0f);
        const XMMATRIX lightView = XMMatrixLookAtLH(lightEye, center, up);
        const XMMATRIX lightProj = XMMatrixOrthographicOffCenterLH(-kRadius, kRadius, -kRadius, kRadius, 0.0f,
                                                                   kRadius * 4.0f + 200.0f);
        XMMATRIX lightVP = lightView * lightProj;

        // 纹素对齐：把世界原点投影到阴影 NDC，按纹素尺寸取整后平移矩阵（世界锚定 → 矩阵随太阳方位变，
        //   但不再随相机/玩家位置变）
        const XMVECTOR originNdc = XMVector3TransformCoord(XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f), lightVP);
        const float texelNdc = 2.0f / static_cast<float>(kSize);
        const float dx = std::round(XMVectorGetX(originNdc) / texelNdc) * texelNdc - XMVectorGetX(originNdc);
        const float dy = std::round(XMVectorGetY(originNdc) / texelNdc) * texelNdc - XMVectorGetY(originNdc);
        lightVP.r[3] = XMVectorSetByIndex(lightVP.r[3], XMVectorGetX(lightVP.r[3]) + dx, 0);
        lightVP.r[3] = XMVectorSetByIndex(lightVP.r[3], XMVectorGetY(lightVP.r[3]) + dy, 1);

        XMStoreFloat4x4(&m_matrices[c], lightVP);
        pfc.lightViewProj[c] = m_matrices[c];
        texelWorld[c] = 2.0f * kRadius / static_cast<float>(kSize);
    }

    // V-27：xyz = 各级纹素世界尺寸，供接收端按「纹素 × tanθ」推导法线偏移与深度 bias
    pfc.shadowParams2 = XMFLOAT4(texelWorld[0], texelWorld[1], texelWorld[2], 0.0f);

    // V-21：x..w = 各级远距离（3 级时 w 写 0；着色器按 shadowParams.x 的级数决定是否读 w）
    float packed[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    for (uint32_t c = 0; c < kCascadeCount; ++c) packed[c] = splits[c];
    pfc.cascadeSplits = XMFLOAT4(packed[0], packed[1], packed[2], packed[3]);
}

void ShadowPass::Render(ID3D12GraphicsCommandList* list, const Terrain& terrain, const Vegetation& vegetation,
                        VegetationPass* vegetationPass, const Props& props, PropPass* propPass) {
    if (!m_texture || !terrain.HasGpu()) return;

    if (!m_firstRender) {
        D3D12_RESOURCE_BARRIER toDepth = MakeTransition(
            m_texture.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        list->ResourceBarrier(1, &toDepth);
    }
    m_firstRender = false;

    const D3D12_VERTEX_BUFFER_VIEW vb = terrain.VertexView();
    const D3D12_INDEX_BUFFER_VIEW ib = terrain.IndexView();

    list->RSSetViewports(1, &m_viewport);
    list->RSSetScissorRects(1, &m_scissor);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    const bool drawVegetation = vegetationPass && vegetationPass->Valid() && vegetation.HasGpu();
    const bool drawProps = propPass && propPass->Valid() && props.HasGpu();

    for (uint32_t c = 0; c < kCascadeCount; ++c) {
        const D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_dsvHeap.Cpu(c);
        list->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
        list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

        // 地形深度（植被/道具绘制会换掉 PSO/根签名/顶点与索引缓冲，所以每级都重新绑定）
        list->SetPipelineState(m_pso.Get());
        list->SetGraphicsRootSignature(m_rootSignature.Get());
        list->SetGraphicsRoot32BitConstants(0, 16, &m_matrices[c]._11, 0);
        list->IASetVertexBuffers(0, 1, &vb);
        list->IASetIndexBuffer(&ib);
        list->DrawIndexedInstanced(terrain.IndexCount(), 1, 0, 0, 0);

        const XMMATRIX lightVP = XMLoadFloat4x4(&m_matrices[c]);

        // M3 植被深度（树/灌木/岩石，共享同一级联 DSV）
        if (drawVegetation) {
            vegetationPass->RenderShadow(list, lightVP, vegetation);
        }

        // M4 道具深度（鸟居/石灯/建筑/树/船…，共享同一级联 DSV）
        if (drawProps) {
            propPass->RenderShadow(list, lightVP, props);
        }
    }

    D3D12_RESOURCE_BARRIER toSrv = MakeTransition(m_texture.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE,
                                                  D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    list->ResourceBarrier(1, &toSrv);
}

}  // namespace si
