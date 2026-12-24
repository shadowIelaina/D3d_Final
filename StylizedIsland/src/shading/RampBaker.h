#pragma once
// 色阶/渐变 LUT 烘焙：256×8 的 RGBA8 贴图，一次性上传到 GPU。
// 行约定（与世界高度/深度对应，供各 Pass 按行采样）：
//   0 Cel 色阶（灰度，默认 3 阶，边界柔和）  1 海水深度渐变   2 草地纵向渐变
//   3 沙滩纵向渐变   4 岩石纵向渐变   5 岩崖纵向渐变   6 树冠渐变   7 树皮渐变
// M6：第 0 行支持运行时调参（阶数 / 柔边 / 暗部底值）→ Rebuild 重烘并覆盖上传；默认参数与旧版逐字节一致。
#include "core/D3D12Common.h"

namespace si {

class DescriptorHeap;
class Uploader;

// M6：Cel 色阶第 0 行的可调参数（默认值 = M1~M5b 确认过的旧版曲线）
struct CelRampParams {
    int steps = 3;          // 色阶数 2..5
    float softness = 1.0f;  // 边界柔边倍率 0.4..2.0（1 = 默认）
    float floor = 0.34f;    // 暗部底值 0.12..0.50（环境光抬升后的最暗档）

    bool operator==(const CelRampParams& o) const {
        return steps == o.steps && softness == o.softness && floor == o.floor;
    }
    bool operator!=(const CelRampParams& o) const { return !(*this == o); }
};

class RampBaker {
public:
    static constexpr uint32_t kWidth = 256;
    static constexpr uint32_t kHeight = 8;

    // srvIndex 由调用方在 shader-visible 堆中预留
    void Create(ID3D12Device* device, Uploader& uploader, DescriptorHeap& srvHeap, uint32_t srvIndex);
    // 运行时重烘（M6）：只重算第 0 行并覆盖上传；纹理当前处于 PIXEL_SHADER_RESOURCE。
    // 会阻塞等待 GPU 拷贝完成（只在用户调参时触发，256×8 小纹理，开销可忽略）。
    void Rebuild(ID3D12Device* device, Uploader& uploader, const CelRampParams& cel);
    void Destroy();

    uint32_t SrvIndex() const { return m_srvIndex; }
    bool Valid() const { return m_texture != nullptr; }

private:
    static void BuildPixels(uint8_t* rgba, const CelRampParams& cel);

    ComPtr<ID3D12Resource> m_texture;
    uint32_t m_srvIndex = 0;
    bool m_created = false;   // 是否已走过一次 Create（决定上传时目标资源的初始状态）
};

}  // namespace si
