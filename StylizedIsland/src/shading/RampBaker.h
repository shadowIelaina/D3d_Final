#pragma once
// 色阶/渐变 LUT 烘焙：256×8 的 RGBA8 贴图，一次性上传到 GPU。
// 行约定（与世界高度/深度对应，供各 Pass 按行采样）：
//   0 Cel 三级色阶（V-23：R 亮部 / G 阴影部 / B 闭塞暗部，各通道独立成阶、边界柔和）
//   1 海水深度渐变   2 草地纵向渐变   3 沙滩纵向渐变   4 岩石纵向渐变
//   5 岩崖纵向渐变   6 树冠渐变   7 树皮渐变
#include "core/D3D12Common.h"

namespace si {

class DescriptorHeap;
class Uploader;
struct StylePack;   // 前置声明（路线 B / B-04）

class RampBaker {
public:
    static constexpr uint32_t kWidth = 256;
    static constexpr uint32_t kHeight = 8;

    // srvIndex 由调用方在 shader-visible 堆中预留
    void Create(ID3D12Device* device, Uploader& uploader, DescriptorHeap& srvHeap, uint32_t srvIndex);
    void Destroy();

    // B-04：设置风格包并重建 LUT 像素（需重新 Create 才上传 GPU）；默认用 StylePack::Shrine()
    // 注意：shrine 预设必须与原硬编码 BuildPixels 逐字节一致
    void SetStyle(const StylePack& style);

    uint32_t SrvIndex() const { return m_srvIndex; }
    bool Valid() const { return m_texture != nullptr; }

private:
    void BuildPixels(uint8_t* rgba);

    const StylePack* m_style = nullptr;   // 为空时回退硬编码 shrine（兼容旧路径）

    ComPtr<ID3D12Resource> m_texture;
    uint32_t m_srvIndex = 0;
};

}  // namespace si
