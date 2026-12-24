#pragma once
// 内嵌 5×7 点阵字体（零依赖 HUD 文字）：运行时生成 R8 图集纹理，按 UV 采样
// 图集布局：16 列 × 7 行，每格 8×8；格子 0..94 = ASCII 32..126，格子 95 = 纯白实心块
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
    static constexpr uint32_t kAtlasW = kCols * kCellW;  // 128
    static constexpr uint32_t kAtlasH = kRows * kCellH;  // 56

    static constexpr float kGlyphW = 5.0f;
    static constexpr float kGlyphH = 7.0f;
    static constexpr float kAdvance = 6.0f;  // 含 1px 字距
    static constexpr uint32_t kSolidCell = 95;

    void Create(ID3D12Device* device, Uploader& uploader, DescriptorHeap& srvHeap, uint32_t srvIndex);
    void Destroy();

    ID3D12Resource* Texture() const { return m_texture.Get(); }
    uint32_t SrvIndex() const { return m_srvIndex; }

    // 输出 u0,v0,u1,v1
    static void GlyphUV(char c, float* outUV);
    static void SolidUV(float* outUV);

private:
    ComPtr<ID3D12Resource> m_texture;
    uint32_t m_srvIndex = 0;
};

}  // namespace si
