#pragma once
// HUD：自绘 5×7 位图文字 + 半透明底板，正交像素坐标（左上原点，y 向下）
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

    // M6 调参面板：右侧独立半透明底板（锚定右上角），与左面板共用同一套排版
    bool showRightPanel = false;
    std::string rightTitle;
    std::vector<HudLine> rightLines;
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
    // 半透明底板 + 顶部金色强调条 + 标题 + 行文本（左 / 右面板共用）
    float MeasurePanelWidth(const std::string& title, const std::vector<HudLine>& lines, float scale,
                            float padding) const;
    void AppendPanel(float originX, float originY, float panelW, const char* title, const std::vector<HudLine>& lines,
                     float scale, float padding);

    BitmapFont m_font;
    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_pso;
    uint32_t m_fontSrvIndex = 0;
    std::vector<Vertex> m_vertices;
    std::vector<Vertex> m_ndc;
};

}  // namespace si
