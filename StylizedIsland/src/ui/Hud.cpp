#include "ui/Hud.h"

#include "core/DescriptorHeap.h"
#include "core/FrameResources.h"
#include "core/Log.h"
#include "core/RootSignatureBuilder.h"
#include "core/ShaderCompiler.h"
#include "core/Uploader.h"
#include "ui/BitmapFont.h"
#include "ui/UiText.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>

namespace si {
namespace {

void UnpackColor(uint32_t argb, float* out) {
    out[0] = static_cast<float>((argb >> 16) & 0xFF) / 255.0f;
    out[1] = static_cast<float>((argb >> 8) & 0xFF) / 255.0f;
    out[2] = static_cast<float>(argb & 0xFF) / 255.0f;
    out[3] = static_cast<float>((argb >> 24) & 0xFF) / 255.0f;
}

}  // namespace

void Hud::Create(ID3D12Device* device, ShaderCompiler& compiler, const wchar_t* vsProfile, const wchar_t* psProfile,
                 DescriptorHeap& srvHeap, Uploader& uploader, DXGI_FORMAT rtvFormat) {
    m_fontSrvIndex = srvHeap.Allocate(1);
    // 图集 = ASCII 5×7 + 中文点阵（按 UiText::Vocabulary() 收集汉字，全部界面文案都在 UiText.h）
    m_font.Create(device, uploader, srvHeap, m_fontSrvIndex, UiText::Vocabulary());

    // 根签名：只有一张 SRV 表（字体图集）+ 静态线性采样器
    RootSignatureBuilder builder;
    builder.AddSrvTable(0, 1, D3D12_SHADER_VISIBILITY_PIXEL);
    builder.AddStaticSampler(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                             D3D12_SHADER_VISIBILITY_PIXEL);
    m_rootSignature = builder.Build(device, L"HudRootSignature");

    ComPtr<IDxcBlob> vsBlob = compiler.Compile(L"Hud.hlsl", L"VSMain", vsProfile);
    ComPtr<IDxcBlob> psBlob = compiler.Compile(L"Hud.hlsl", L"PSMain", psProfile);

    D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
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

    pso.DepthStencilState.DepthEnable = FALSE;
    pso.DepthStencilState.StencilEnable = FALSE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

    pso.InputLayout = {layout, _countof(layout)};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1;
    pso.RTVFormats[0] = rtvFormat;
    pso.SampleDesc.Count = 1;

    SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_pso)), "CreateGraphicsPipelineState(HUD)");
    LogInfo("HUD 初始化完成（位图字体 / 正交 Quad 合成）");
}

void Hud::Destroy() {
    m_vertices.clear();
    m_ndc.clear();
    m_pso.Reset();
    m_rootSignature.Reset();
    m_font.Destroy();
}

void Hud::AppendQuad(float x, float y, float w, float h, const float* uv, uint32_t argb) {
    float c[4];
    UnpackColor(argb, c);

    const Vertex a{{x, y}, {uv[0], uv[1]}, {c[0], c[1], c[2], c[3]}};
    const Vertex b{{x + w, y}, {uv[2], uv[1]}, {c[0], c[1], c[2], c[3]}};
    const Vertex d{{x + w, y + h}, {uv[2], uv[3]}, {c[0], c[1], c[2], c[3]}};
    const Vertex e{{x, y + h}, {uv[0], uv[3]}, {c[0], c[1], c[2], c[3]}};

    m_vertices.push_back(a);
    m_vertices.push_back(b);
    m_vertices.push_back(d);
    m_vertices.push_back(a);
    m_vertices.push_back(d);
    m_vertices.push_back(e);
}

void Hud::AppendGradientQuad(float x, float y, float w, float h, uint32_t topArgb, uint32_t bottomArgb) {
    float uv[4];
    BitmapFont::SolidUV(uv);

    float top[4];
    float bottom[4];
    UnpackColor(topArgb, top);
    UnpackColor(bottomArgb, bottom);

    const Vertex a{{x, y}, {uv[0], uv[1]}, {top[0], top[1], top[2], top[3]}};
    const Vertex b{{x + w, y}, {uv[2], uv[1]}, {top[0], top[1], top[2], top[3]}};
    const Vertex d{{x + w, y + h}, {uv[2], uv[3]}, {bottom[0], bottom[1], bottom[2], bottom[3]}};
    const Vertex e{{x, y + h}, {uv[0], uv[3]}, {bottom[0], bottom[1], bottom[2], bottom[3]}};

    m_vertices.push_back(a);
    m_vertices.push_back(b);
    m_vertices.push_back(d);
    m_vertices.push_back(a);
    m_vertices.push_back(d);
    m_vertices.push_back(e);
}

void Hud::AppendText(float x, float y, float scale, uint32_t argb, const char* text) {
    // HUD 直接用屏幕像素（resScale = 1）：ASCII 走 5×7 点阵，汉字走中文点阵（12/16/24 px 自动选档、按 ASCII 字高居中）
    float cursor = x;
    const char* p = text;
    BitmapFont::GlyphQuad g;
    while (BitmapFont::NextGlyph(p, scale, 1.0f, g)) {
        if (!g.space) AppendQuad(cursor, y + g.yOff, g.w, g.h, g.uv, argb);
        cursor += g.advance;
    }
}

void Hud::Build(const HudData& data) {
    m_vertices.clear();

    if (data.gradientBackground) {
        AppendGradientQuad(0.0f, 0.0f, static_cast<float>(data.screenW), static_cast<float>(data.screenH),
                           data.bgTop, data.bgBottom);
    }
    if (!data.showPanel) return;

    const float scale = data.scale;
    const float lineHeight = (BitmapFont::kGlyphH + 3.0f) * scale;
    const float padding = 10.0f;

    // 计算版心宽度：按实际排版宽度量（UTF-8 混排：ASCII 5×7 + 汉字点阵；不能用字节数）
    float maxWidth = BitmapFont::TextWidth(data.title.c_str(), scale * 1.15f, 1.0f);
    for (const HudLine& line : data.lines) {
        maxWidth = std::max(maxWidth, BitmapFont::TextWidth(line.text.c_str(), scale, 1.0f));
    }
    const float panelW = maxWidth + padding * 2.0f;
    const float panelH = lineHeight * (static_cast<float>(data.lines.size()) + 1.6f) + padding * 2.0f;
    const float originX = 14.0f;
    const float originY = 14.0f;

    // 底板 + 顶部强调条（暖金色，呼应原神 UI 的描边感）
    float solid[4];
    BitmapFont::SolidUV(solid);
    AppendQuad(originX, originY, panelW, panelH, solid, 0x8C0B1220u);
    AppendQuad(originX, originY, panelW, 2.0f, solid, 0xE6FFC24Du);

    AppendText(originX + padding, originY + padding, scale * 1.15f, 0xFFFFD98Au, data.title.c_str());

    float y = originY + padding + lineHeight * 1.6f;
    for (const HudLine& line : data.lines) {
        AppendText(originX + padding, y, scale, line.color, line.text.c_str());
        y += lineHeight;
    }
}

void Hud::Render(ID3D12GraphicsCommandList* list, UploadArena& arena, DescriptorHeap& srvHeap, uint32_t screenW,
                 uint32_t screenH) {
    if (m_vertices.empty()) return;

    // 像素坐标 → NDC（y 向下翻转）
    m_ndc.resize(m_vertices.size());
    const float sx = 2.0f / static_cast<float>(screenW);
    const float sy = 2.0f / static_cast<float>(screenH);
    for (size_t i = 0; i < m_vertices.size(); ++i) {
        m_ndc[i] = m_vertices[i];
        m_ndc[i].pos[0] = m_vertices[i].pos[0] * sx - 1.0f;
        m_ndc[i].pos[1] = 1.0f - m_vertices[i].pos[1] * sy;
    }

    const uint64_t bytes = m_ndc.size() * sizeof(Vertex);
    const D3D12_GPU_VIRTUAL_ADDRESS vb = arena.Write(m_ndc.data(), bytes, 16);

    ID3D12DescriptorHeap* heaps[] = {srvHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetPipelineState(m_pso.Get());
    list->SetGraphicsRootSignature(m_rootSignature.Get());
    list->SetGraphicsRootDescriptorTable(0, srvHeap.Gpu(m_fontSrvIndex));

    D3D12_VERTEX_BUFFER_VIEW view{};
    view.BufferLocation = vb;
    view.SizeInBytes = static_cast<UINT>(bytes);
    view.StrideInBytes = sizeof(Vertex);
    list->IASetVertexBuffers(0, 1, &view);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list->DrawInstanced(static_cast<UINT>(m_ndc.size()), 1, 0, 0);
}

}  // namespace si
