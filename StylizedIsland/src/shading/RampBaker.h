#pragma once
// 色阶/渐变 LUT 烘焙：256×8 的 RGBA8 贴图，一次性上传到 GPU。
// 行约定（与世界高度/深度对应，供各 Pass 按行采样）：
//   0 Cel 色阶（灰度，3 阶，边界柔和）  1 海水深度渐变   2 草地纵向渐变
//   3 沙滩纵向渐变   4 岩石纵向渐变   5 岩崖纵向渐变   6 树冠渐变   7 树皮渐变
#include "core/D3D12Common.h"

namespace si {

class DescriptorHeap;
class Uploader;

class RampBaker {
public:
    static constexpr uint32_t kWidth = 256;
    static constexpr uint32_t kHeight = 8;

    // srvIndex 由调用方在 shader-visible 堆中预留
    void Create(ID3D12Device* device, Uploader& uploader, DescriptorHeap& srvHeap, uint32_t srvIndex);
    void Destroy();

    uint32_t SrvIndex() const { return m_srvIndex; }
    bool Valid() const { return m_texture != nullptr; }

private:
    static void BuildPixels(uint8_t* rgba);

    ComPtr<ID3D12Resource> m_texture;
    uint32_t m_srvIndex = 0;
};

}  // namespace si
