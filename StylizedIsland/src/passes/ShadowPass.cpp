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
    // 批次14：按用户要求保持「参考截图的光影效果」→ 使用与参考图一致的原 CSM（随相机视锥级联，树/地形/道具投影完整）。
    //   批次13 的世界锚定静态正交盒虽然不随玩家移动，但大范围粗纹素下树影/地形投影大量缺失（用户反馈“阴影都没了”），
    //   故恢复 CSM：明亮日光 + 完整清晰的投影与明暗交界（亮部由着色器直射系数 0.82 收一档，不再过曝）。
    static constexpr float kSplitRatios[kCascadeCount] = {0.35f, 0.85f, 2.20f};
    static constexpr float kSplitFarLimit[kCascadeCount] = {0.50f, 0.75f, 0.95f};
    float splits[kCascadeCount]{};
    float texelWorld[kCascadeCount]{};
    for (uint32_t c = 0; c < kCascadeCount; ++c) {
        splits[c] = std::clamp(cameraDistance * kSplitRatios[c], cameraNear + static_cast<float>(c + 1),
                               cameraFar * kSplitFarLimit[c]);
    }

    const XMVECTOR eye = XMVectorSet(cameraPos.x, cameraPos.y, cameraPos.z, 1.0f);
    const XMMATRIX invVP = invViewProj;

    // 四条视锥角射线（远平面 z=1）
    XMVECTOR rays[4];
    {
        const float xs[4] = {-1.0f, 1.0f, -1.0f, 1.0f};
        const float ys[4] = {-1.0f, -1.0f, 1.0f, 1.0f};
        for (int i = 0; i < 4; ++i) {
            const XMVECTOR farP = XMVector3TransformCoord(XMVectorSet(xs[i], ys[i], 1.0f, 1.0f), invVP);
            rays[i] = XMVector3Normalize(farP - eye);
        }
    }

    const XMVECTOR sun = XMVector3Normalize(XMVectorSet(sunDir.x, sunDir.y, sunDir.z, 0.0f));
    const float sunY = XMVectorGetY(sun);
    const XMVECTOR up = (std::fabs(sunY) > 0.95f) ? XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f) : XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);

    for (uint32_t c = 0; c < kCascadeCount; ++c) {
        const float nearD = (c == 0) ? cameraNear : splits[c - 1];
        const float farD = splits[c];

        // 8 个角点 → 包围球
        XMVECTOR corners[8];
        for (int i = 0; i < 4; ++i) {
            corners[i] = eye + rays[i] * nearD;
            corners[i + 4] = eye + rays[i] * farD;
        }
        XMVECTOR center = XMVectorZero();
        for (int i = 0; i < 8; ++i) center += corners[i];
        center *= (1.0f / 8.0f);

        float radius = 0.0f;
        for (int i = 0; i < 8; ++i) {
            const float d = XMVectorGetX(XMVector3Length(corners[i] - center));
            radius = std::max(radius, d);
        }
        // 量化包围半径，减少相机移动时的阴影抖动
        radius = std::ceil(radius * 8.0f) / 8.0f + 1.0f;

        const XMVECTOR lightEye = center - sun * (radius * 2.0f + 50.0f);
        const XMMATRIX lightView = XMMatrixLookAtLH(lightEye, center, up);
        const XMMATRIX lightProj = XMMatrixOrthographicOffCenterLH(-radius, radius, -radius, radius, 0.0f,
                                                                   radius * 4.0f + 200.0f);
        XMMATRIX lightVP = lightView * lightProj;

        // 纹素对齐：把世界原点投影到阴影 NDC，按纹素尺寸取整后平移矩阵
        const XMVECTOR originNdc = XMVector3TransformCoord(XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f), lightVP);
        const float texelNdc = 2.0f / static_cast<float>(kSize);
        const float dx = std::round(XMVectorGetX(originNdc) / texelNdc) * texelNdc - XMVectorGetX(originNdc);
        const float dy = std::round(XMVectorGetY(originNdc) / texelNdc) * texelNdc - XMVectorGetY(originNdc);
        lightVP.r[3] = XMVectorSetByIndex(lightVP.r[3], XMVectorGetX(lightVP.r[3]) + dx, 0);
        lightVP.r[3] = XMVectorSetByIndex(lightVP.r[3], XMVectorGetY(lightVP.r[3]) + dy, 1);

        XMStoreFloat4x4(&m_matrices[c], lightVP);
        pfc.lightViewProj[c] = m_matrices[c];
        texelWorld[c] = 2.0f * radius / static_cast<float>(kSize);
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
