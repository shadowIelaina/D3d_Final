#include "passes/PropPass.h"

#include "core/Log.h"
#include "core/RootSignatureBuilder.h"
#include "core/ShaderCompiler.h"
#include "scene/Props.h"

using namespace DirectX;

namespace si {
namespace {

D3D12_BLEND_DESC OpaqueBlend() {
    D3D12_BLEND_DESC blend{};
    blend.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    return blend;
}

D3D12_GRAPHICS_PIPELINE_STATE_DESC BasePso(ID3D12RootSignature* root, DXGI_FORMAT rtvFormat) {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = root;
    pso.BlendState = OpaqueBlend();
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.FrontCounterClockwise = FALSE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    pso.DepthStencilState.DepthEnable = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    pso.DepthStencilState.StencilEnable = FALSE;
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1;
    pso.RTVFormats[0] = rtvFormat;
    pso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    pso.SampleDesc.Count = 1;
    return pso;
}

}  // namespace

void PropPass::Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat) {
    // ── 主通道根签名：与 TerrainPass / VegetationPass 相同的前两项（共用它的 SRV 表），
    //      P1.5 追加根 SRV t3 = 主角逐帧动画表（无描述符；静态道具不读它，零回归） ──
    {
        RootSignatureBuilder builder;
        builder.AddRootCbv(0, D3D12_SHADER_VISIBILITY_ALL);
        builder.AddSrvTable(0, 3, D3D12_SHADER_VISIBILITY_PIXEL);  // t0(未用) / t1 ramp / t2 shadow array
        builder.AddRootSrv(3, D3D12_SHADER_VISIBILITY_VERTEX);     // t3 hero anim
        builder.AddStaticSampler(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_WRAP,
                                 D3D12_SHADER_VISIBILITY_PIXEL);
        builder.AddStaticSampler(1, D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT,
                                 D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_SHADER_VISIBILITY_PIXEL, 0,
                                 D3D12_COMPARISON_FUNC_LESS_EQUAL);
        builder.AddStaticSampler(3, D3D12_FILTER_MIN_MAG_MIP_POINT, D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                                 D3D12_SHADER_VISIBILITY_PIXEL);
        m_rootSignature = builder.Build(device, L"PropRootSignature",
                                        D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);
    }

    ComPtr<IDxcBlob> vsBlob = compiler.Compile(L"Prop.hlsl", L"VSMain", compiler.VsProfile());
    ComPtr<IDxcBlob> psBlob = compiler.Compile(L"Prop.hlsl", L"PSMain", compiler.PsProfile());
    ComPtr<IDxcBlob> outlineVs = compiler.Compile(L"Prop.hlsl", L"VSOutline", compiler.VsProfile());
    ComPtr<IDxcBlob> outlinePs = compiler.Compile(L"Prop.hlsl", L"PSOutline", compiler.PsProfile());
    ComPtr<IDxcBlob> contactVs = compiler.Compile(L"Prop.hlsl", L"VSContact", compiler.VsProfile());
    ComPtr<IDxcBlob> contactPs = compiler.Compile(L"Prop.hlsl", L"PSContact", compiler.PsProfile());
    // P1.5 H-04：主角入口（查逐帧动画表）。单独一套 PSO 而不是给共享入口加分支，
    //   是因为 CollectiblePass 也复用 VSMain/VSOutline，改共享顶点签名会让它的 PSO 建不出来。
    ComPtr<IDxcBlob> heroVs = compiler.Compile(L"Prop.hlsl", L"VSMainHero", compiler.VsProfile());
    ComPtr<IDxcBlob> heroOutlineVs = compiler.Compile(L"Prop.hlsl", L"VSOutlineHero", compiler.VsProfile());

    // 槽 0：PropVertex（48B）；槽 1：PropInstance（48B，PER_INSTANCE_DATA）
    D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 40, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"INSTPOS", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTYAW", 0, DXGI_FORMAT_R32_FLOAT, 1, 12, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTSCALE", 0, DXGI_FORMAT_R32_FLOAT, 1, 16, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTBOB", 0, DXGI_FORMAT_R32_FLOAT, 1, 20, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTSWAY", 0, DXGI_FORMAT_R32_FLOAT, 1, 24, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTTINT", 0, DXGI_FORMAT_R32_FLOAT, 1, 28, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTOUTLINE", 0, DXGI_FORMAT_R32_FLOAT, 1, 32, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
    };

    // ── 主 PSO：双面、写深度 ──
    {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = BasePso(m_rootSignature.Get(), rtvFormat);
        pso.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
        pso.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};
        pso.InputLayout = {layout, _countof(layout)};
        SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_pso)), "CreateGraphicsPipelineState(Prop)");

        // P1.5：主角主通道 PSO（同布局、同根签名，只有 VS 换成查动画表的 VSMainHero）
        pso.VS = {heroVs->GetBufferPointer(), heroVs->GetBufferSize()};
        SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_heroPso)),
                 "CreateGraphicsPipelineState(PropHero)");
    }

    // ── 描边 PSO：CULL_FRONT（只画背面壳）+ 不写深度 ──
    {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = BasePso(m_rootSignature.Get(), rtvFormat);
        pso.VS = {outlineVs->GetBufferPointer(), outlineVs->GetBufferSize()};
        pso.PS = {outlinePs->GetBufferPointer(), outlinePs->GetBufferSize()};
        pso.InputLayout = {layout, _countof(layout)};
        pso.RasterizerState.CullMode = D3D12_CULL_MODE_FRONT;
        pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_outlinePso)),
                 "CreateGraphicsPipelineState(PropOutline)");

        // P1.5：主角描边 PSO（用逐帧平滑法线外扩，重合顶点不裂）
        pso.VS = {heroOutlineVs->GetBufferPointer(), heroOutlineVs->GetBufferSize()};
        SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_heroOutlinePso)),
                 "CreateGraphicsPipelineState(PropHeroOutline)");
    }

    // ── 接触阴影 PSO：alpha 混合、不写深度、双面 ──
    {
        D3D12_INPUT_ELEMENT_DESC contactLayout[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT, 0, 20, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        };
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = BasePso(m_rootSignature.Get(), rtvFormat);
        pso.VS = {contactVs->GetBufferPointer(), contactVs->GetBufferSize()};
        pso.PS = {contactPs->GetBufferPointer(), contactPs->GetBufferSize()};
        pso.InputLayout = {contactLayout, _countof(contactLayout)};
        D3D12_RENDER_TARGET_BLEND_DESC& rt = pso.BlendState.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        rt.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        rt.BlendOp = D3D12_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D12_BLEND_ONE;
        rt.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_contactPso)),
                 "CreateGraphicsPipelineState(PropContact)");
    }

    // ── 阴影通道：与 VegetationPass 相同的 b0 布局，P1.5 追加 b1（heroAnim0/1）+ 根 SRV t3，
    //      主角另用 VSMainHero 入口（植被/静态道具仍走 VSMainInstanced，输入布局与前一致） ──
    {
        RootSignatureBuilder builder;
        builder.AddRootConstants(0, 16, D3D12_SHADER_VISIBILITY_VERTEX);
        builder.AddRootConstants(1, 8, D3D12_SHADER_VISIBILITY_VERTEX);   // heroAnim0 / heroAnim1
        builder.AddRootSrv(3, D3D12_SHADER_VISIBILITY_VERTEX);            // t3 hero anim
        m_shadowRootSignature = builder.Build(device, L"PropShadowRootSignature",
                                              D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);
    }

    ComPtr<IDxcBlob> shadowVs = compiler.Compile(L"ShadowDepth.hlsl", L"VSMainInstanced", compiler.VsProfile());
    ComPtr<IDxcBlob> heroShadowVs = compiler.Compile(L"ShadowDepth.hlsl", L"VSMainHero", compiler.VsProfile());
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
             "CreateGraphicsPipelineState(PropShadow)");

    // P1.5：主角阴影 PSO（同布局、同根签名，VS 换成查动画表的 VSMainHero）
    spso.VS = {heroShadowVs->GetBufferPointer(), heroShadowVs->GetBufferSize()};
    SI_CHECK(device->CreateGraphicsPipelineState(&spso, IID_PPV_ARGS(&m_heroShadowPso)),
             "CreateGraphicsPipelineState(PropHeroShadow)");

    LogInfo("道具 Pass 就绪（主通道 + 接触阴影 + 细描边 + 阴影实例化；主角 3 套 Hero PSO）");
}

void PropPass::Destroy() {
    m_heroShadowPso.Reset();
    m_heroOutlinePso.Reset();
    m_heroPso.Reset();
    m_shadowPso.Reset();
    m_contactPso.Reset();
    m_outlinePso.Reset();
    m_pso.Reset();
    m_shadowRootSignature.Reset();
    m_rootSignature.Reset();
}

void PropPass::Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                      D3D12_CPU_DESCRIPTOR_HANDLE rtv, D3D12_CPU_DESCRIPTOR_HANDLE dsv, const Props& props,
                      DescriptorHeap& srvHeap, uint32_t srvTableBase, uint32_t width, uint32_t height,
                      bool drawOutline) {
    if (!m_pso || !props.HasGpu()) return;

    // 不清理深度：接在植被之后，与地形共享主深度缓冲
    list->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
    D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
    D3D12_RECT scissor{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);

    ID3D12DescriptorHeap* heaps[] = {srvHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRootSignature(m_rootSignature.Get());
    list->SetGraphicsRootConstantBufferView(0, frameConstants);
    list->SetGraphicsRootDescriptorTable(1, srvHeap.Gpu(srvTableBase));
    // P1.5 H-04：主角动画表走根 SRV（静态道具不读它）
    list->SetGraphicsRootShaderResourceView(2, props.HeroAnimGpuAddress());
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // 1) 接触阴影（贴地暗斑，先画；不写深度，道具再覆盖上去）
    if (m_contactPso && props.ContactIndexCount() > 0) {
        list->SetPipelineState(m_contactPso.Get());
        const D3D12_VERTEX_BUFFER_VIEW vb = props.ContactVb();
        const D3D12_INDEX_BUFFER_VIEW ib = props.ContactIb();
        list->IASetVertexBuffers(0, 1, &vb);
        list->IASetIndexBuffer(&ib);
        list->DrawIndexedInstanced(props.ContactIndexCount(), 1, 0, 0, 0);
    }

    // P4 V-31：主角脚下跟随柔边暗斑（同一套 PSO，顶点每帧按 PlayerPose 重写）
    if (m_contactPso && props.HeroContactIndexCount() > 0) {
        list->SetPipelineState(m_contactPso.Get());
        const D3D12_VERTEX_BUFFER_VIEW vb = props.HeroContactVb();
        const D3D12_INDEX_BUFFER_VIEW ib = props.HeroContactIb();
        list->IASetVertexBuffers(0, 1, &vb);
        list->IASetIndexBuffer(&ib);
        list->DrawIndexedInstanced(props.HeroContactIndexCount(), 1, 0, 0, 0);
    }

    // 2) 道具主体（主角网格换 Hero PSO：位置从逐帧动画表取）
    for (uint32_t i = 0; i < props.MeshCount(); ++i) {
        const PropDrawData& d = props.Draw(i);
        if (d.indexCount == 0 || d.instanceCount == 0) continue;
        const bool heroMail = props.Mesh(i).heroAnim && m_heroPso;
        list->SetPipelineState(heroMail ? m_heroPso.Get() : m_pso.Get());
        const D3D12_VERTEX_BUFFER_VIEW vbs[2] = {d.meshVb, d.instanceVb};
        list->IASetVertexBuffers(0, 2, vbs);
        list->IASetIndexBuffer(&d.meshIb);
        list->DrawIndexedInstanced(d.indexCount, d.instanceCount, 0, 0, 0);
    }

    // 3) 细描边（inverted hull，只画背面壳；不写深度）
    if (drawOutline && m_outlinePso) {
        for (uint32_t i = 0; i < props.MeshCount(); ++i) {
            if (!props.Mesh(i).outlineUsed) continue;
            const PropDrawData& d = props.Draw(i);
            if (d.indexCount == 0 || d.instanceCount == 0) continue;
            const bool heroMail = props.Mesh(i).heroAnim && m_heroOutlinePso;
            list->SetPipelineState(heroMail ? m_heroOutlinePso.Get() : m_outlinePso.Get());
            const D3D12_VERTEX_BUFFER_VIEW vbs[2] = {d.meshVb, d.instanceVb};
            list->IASetVertexBuffers(0, 2, vbs);
            list->IASetIndexBuffer(&d.meshIb);
            list->DrawIndexedInstanced(d.indexCount, d.instanceCount, 0, 0, 0);
        }
    }
}

void PropPass::RenderShadow(ID3D12GraphicsCommandList* list, const XMMATRIX& lightViewProj, const Props& props) {
    if (!m_shadowPso || !props.HasGpu()) return;

    XMFLOAT4X4 mat{};
    XMStoreFloat4x4(&mat, lightViewProj);

    list->SetPipelineState(m_shadowPso.Get());
    list->SetGraphicsRootSignature(m_shadowRootSignature.Get());
    list->SetGraphicsRoot32BitConstants(0, 16, &mat._11, 0);
    // P1.5 H-05：阴影 pass 与主通道吃同一份姿态 → 主角影子跟着动作走，不与身体错开
    const XMFLOAT4 anim01[2] = {props.HeroAnim0(), props.HeroAnim1()};
    list->SetGraphicsRoot32BitConstants(1, 8, anim01, 0);
    list->SetGraphicsRootShaderResourceView(2, props.HeroAnimGpuAddress());
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    for (uint32_t i = 0; i < props.MeshCount(); ++i) {
        const PropDrawData& d = props.Draw(i);
        if (d.indexCount == 0 || d.instanceCount == 0) continue;
        const bool heroMail = props.Mesh(i).heroAnim && m_heroShadowPso;
        list->SetPipelineState(heroMail ? m_heroShadowPso.Get() : m_shadowPso.Get());
        const D3D12_VERTEX_BUFFER_VIEW vbs[2] = {d.meshVb, d.instanceVb};
        list->IASetVertexBuffers(0, 2, vbs);
        list->IASetIndexBuffer(&d.meshIb);
        list->DrawIndexedInstanced(d.indexCount, d.instanceCount, 0, 0, 0);
    }
}

}  // namespace si
