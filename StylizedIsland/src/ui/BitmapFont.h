#pragma once
// 内嵌点阵字体（零第三方依赖）：ASCII 5×7 点阵 + 中文 GDI 点阵，共用同一张 R8 图集
// 图集布局（1024×1024 R8）：
//   · x∈[0,128) y∈[0,56)：16 列 × 7 行，每格 8×8；格子 0..94 = ASCII 32..126，格子 95 = 纯白实心块
//   · y≥64：中文点阵，格子 26×26、每行 39 格；每个汉字按 12 / 16 / 24 px 三档各占一格（宋体，非抗锯齿，像素风）
// 中文在 Create 时用 GDI（gdi32，Win32 自带）按 UiText::Vocabulary() 光栅化；
// 若字体缺失 / 光栅化失败则只保留 ASCII（汉字退化为 '?'）；设备重建时复用缓存的字集，只重传纹理。
#include "core/D3D12Common.h"

namespace si {

class Uploader;
class DescriptorHeap;

class BitmapFont {
public:
    static constexpr uint32_t kCellW = 8;
    static constexpr uint32_t kCellH = 8;
    static constexpr uint32_t kCols = 16;
    static constexpr uint32_t kRows = 7;
    static constexpr uint32_t kAsciiW = kCols * kCellW;  // 128
    static constexpr uint32_t kAsciiH = kRows * kCellH;  // 56
    static constexpr uint32_t kAtlasW = 1024;
    static constexpr uint32_t kAtlasH = 1024;

    static constexpr float kGlyphW = 5.0f;
    static constexpr float kGlyphH = 7.0f;
    static constexpr float kAdvance = 6.0f;  // 含 1px 字距
    static constexpr uint32_t kSolidCell = 95;

    // ── 中文点阵参数 ──
    static constexpr int kCjkBucketCount = 3;
    static constexpr int kCjkSizes[kCjkBucketCount] = {12, 16, 24};  // 三档字号（1080p 逻辑像素）
    static constexpr uint32_t kCjkCell = 26;                         // 格子边长（含左右各 1px 留白）
    static constexpr uint32_t kCjkCols = 39;                         // 每行格数（39×26 = 1014 ≤ 1024）
    static constexpr uint32_t kCjkTop = 64;                          // 起始 y（ASCII 区占 0..55）
    static constexpr uint32_t kCjkMaxCells = ((kAtlasH - kCjkTop) / kCjkCell) * kCjkCols;  // 1404 格 = 468 字 × 3 档
    static constexpr float kCjkGap = 1.0f;                           // 汉字字距（逻辑像素）

    // cjkVocabulary = UiText::Vocabulary()（启动时收集汉字字形；nullptr = 只建 ASCII）
    void Create(ID3D12Device* device, Uploader& uploader, DescriptorHeap& srvHeap, uint32_t srvIndex,
                const char* cjkVocabulary = nullptr);
    void Destroy();

    ID3D12Resource* Texture() const { return m_texture.Get(); }
    uint32_t SrvIndex() const { return m_srvIndex; }

    // 输出 u0,v0,u1,v1（ASCII 5×7 字形 / 纯白实心块）
    static void GlyphUV(char c, float* outUV);
    static void SolidUV(float* outUV);

    // ── UTF-8 文本遍历 / 度量（Hud 与 NavOverlay 共用） ──
    struct GlyphQuad {
        bool space = false;    // 空格类（不画 quad，只走 advance）
        float advance = 0.0f;  // 屏幕像素步进
        float w = 0.0f;        // 屏幕像素宽
        float h = 0.0f;        // 屏幕像素高
        float yOff = 0.0f;     // 相对行顶的垂直偏移（汉字按 ASCII 字高居中）
        float uv[4] = {0, 0, 0, 0};
    };
    // 取下一个字形并前进 p。scale = ASCII 字号（屏幕像素，已含分辨率缩放）；resScale = 分辨率缩放因子
    // （Hud 直接用像素坐标 → 1.0；NavOverlay 以 1080p 为基准乘 s → s）。
    static bool NextGlyph(const char*& p, float scale, float resScale, GlyphQuad& out);
    static float TextWidth(const char* text, float scale, float resScale);
    // 中文点阵是否可用（GDI 光栅化是否成功）
    static bool CjkReady();
    // 已光栅化的汉字数量（日志用）
    static uint32_t CjkGlyphCount();

private:
    ComPtr<ID3D12Resource> m_texture;
    uint32_t m_srvIndex = 0;
};

}  // namespace si
