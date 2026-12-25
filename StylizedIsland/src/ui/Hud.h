#pragma once
// HUD：自绘位图文字（ASCII 5×7 点阵 + 中文点阵，UTF-8 混排）+ 半透明底板，正交像素坐标（左上原点，y 向下）
#include <string>
#include <vector>

#include "core/D3D12Common.h"
#include "ui/BitmapFont.h"

namespace si {

class DescriptorHeap;
class ShaderCompiler;
class Uploader;
struct UploadArena;

struct HudLine {
    std::string text;
    uint32_t color = 0xFFE8F4FFu;  // 0xAARRGGBB
};

struct HudData {
    std::string title;
    std::vector<HudLine> lines;
    bool showPanel = true;
    float scale = 2.0f;

    // M0 还没有真实天空，用一层顶点渐变当背景；M2 起关闭
    bool gradientBackground = false;
    uint32_t bgTop = 0xFF6FC3E8u;
    uint32_t bgBottom = 0xFFDFF2F7u;
    uint32_t screenW = 1920;
    uint32_t screenH = 1080;
};

class Hud {
public:
    void Create(ID3D12Device* device, ShaderCompiler& compiler, const wchar_t* vsProfile, const wchar_t* psProfile,
                DescriptorHeap& srvHeap, Uploader& uploader, DXGI_FORMAT rtvFormat);
    void Destroy();

    // 把文字排版成四边形顶点（像素坐标）
    void Build(const HudData& data);

    // 绘制到当前绑定的 RTV
    void Render(ID3D12GraphicsCommandList* list, UploadArena& arena, DescriptorHeap& srvHeap, uint32_t screenW,
                uint32_t screenH);

    uint32_t VertexCount() const { return static_cast<uint32_t>(m_vertices.size()); }
    bool HasContent() const { return !m_vertices.empty(); }

    // 导出字体图集 SRV 索引（路线 C：NavOverlay 复用同一张字体图集，不再另建）
    uint32_t FontSrvIndex() const { return m_fontSrvIndex; }

private:
    struct Vertex {
        float pos[2];
        float uv[2];
        float col[4];
    };

    void AppendQuad(float x, float y, float w, float h, const float* uv, uint32_t argb);
    // 顶点色渐变的整屏四边形（顶部 → 底部插值）
    void AppendGradientQuad(float x, float y, float w, float h, uint32_t topArgb, uint32_t bottomArgb);
    void AppendText(float x, float y, float scale, uint32_t argb, const char* text);

    BitmapFont m_font;
    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_pso;
    uint32_t m_fontSrvIndex = 0;
    std::vector<Vertex> m_vertices;
    std::vector<Vertex> m_ndc;
};

}  // namespace si
