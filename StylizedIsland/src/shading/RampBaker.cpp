#include "shading/RampBaker.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/DescriptorHeap.h"
#include "core/Log.h"
#include "core/Uploader.h"

namespace si {
namespace {

void WritePixel(uint8_t* p, float r, float g, float b) {
    auto toByte = [](float v) {
        v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
        return static_cast<uint8_t>(v * 255.0f + 0.5f);
    };
    p[0] = toByte(r);
    p[1] = toByte(g);
    p[2] = toByte(b);
    p[3] = 255;
}

// 柔和阶跃：把 [a,b] 之间的过渡压缩到 softness 宽度内
float SoftStep(float t, float a, float b, float softness) {
    const float lo = a - softness;
    const float hi = a + softness;
    (void)b;
    if (t <= lo) return 0.0f;
    if (t >= hi) return 1.0f;
    float x = (t - lo) / (hi - lo);
    return x * x * (3.0f - 2.0f * x);
}

float Lerp(float a, float b, float t) { return a + (b - a) * t; }

// M6：Cel 色阶曲线（第 0 行）。th[i] = 第 i 个色阶边界（半兰伯特域），权重按"前重后轻"分配，
// 总增量 = 1 - floor，所以最亮档恒为 1.0。3 阶时用旧版权重/柔边（0.30/0.28/0.08，0.035/0.030/0.020），
// 默认参数 (3, 1.0, 0.34) 与 M1~M5b 的旧曲线逐字节一致。
float CelValue(float t, const CelRampParams& cel) {
    static const float kTh[4][5] = {
        {0.48f, 0.93f, 0.00f, 0.00f, 0.00f},   // 2 阶
        {0.36f, 0.66f, 0.93f, 0.00f, 0.00f},   // 3 阶（旧版）
        {0.30f, 0.52f, 0.74f, 0.93f, 0.00f},   // 4 阶
        {0.26f, 0.42f, 0.58f, 0.76f, 0.93f},   // 5 阶
    };
    static const float kLegacyW[3] = {0.30f, 0.28f, 0.08f};
    static const float kLegacySoft[3] = {0.035f, 0.030f, 0.020f};

    const int n = std::clamp(cel.steps, 2, 5);
    const float span = 1.0f - cel.floor;
    float w[5] = {};
    float s[5] = {};
    if (n == 3) {
        const float k = span / 0.66f;   // floor=0.34 时 k=1 → 与旧版权重一致
        for (int i = 0; i < 3; ++i) {
            w[i] = kLegacyW[i] * k;
            s[i] = kLegacySoft[i] * cel.softness;
        }
    } else {
        float rel[5] = {};
        float sum = 0.0f;
        for (int i = 0; i < n; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(n - 1);
            rel[i] = 1.0f - 0.7333333f * u;   // 首档 1.0 → 末档 ≈ 0.267（与旧版 0.30/0.28/0.08 的比例同族）
            sum += rel[i];
        }
        for (int i = 0; i < n; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(n - 1);
            w[i] = span * rel[i] / sum;
            s[i] = Lerp(0.035f, 0.020f, u) * cel.softness;
        }
    }

    float v = cel.floor;
    const float* th = kTh[n - 2];
    for (int i = 0; i < n; ++i) v += w[i] * SoftStep(t, th[i], 0.0f, s[i]);
    return v;
}

}  // namespace

void RampBaker::BuildPixels(uint8_t* rgba, const CelRampParams& cel) {
    for (uint32_t x = 0; x < kWidth; ++x) {
        const float t = static_cast<float>(x) / static_cast<float>(kWidth - 1);

        for (uint32_t row = 0; row < kHeight; ++row) {
            uint8_t* p = rgba + (static_cast<size_t>(row) * kWidth + x) * 4;

            switch (row) {
                case 0: {  // Cel 色阶：默认 3 阶，暗部 0.34 起步（配合环境光抬升）；M6 可调
                    const float v = CelValue(t, cel);
                    WritePixel(p, v, v, v);
                    break;
                }
                case 1: {  // 海水深度：浅碧 → 深蓝
                    float r = Lerp(0.46f, 0.03f, t);
                    float g = Lerp(0.86f, 0.20f, t);
                    float b = Lerp(0.82f, 0.56f, t);
                    WritePixel(p, r, g, b);
                    break;
                }
                case 2: {  // 草地纵向：底部青绿 → 顶部亮黄绿（顶部不过亮，远看是草地纹理而非一粒粒亮点）
                    float r = Lerp(0.16f, 0.58f, t);
                    float g = Lerp(0.44f, 0.78f, t);
                    float b = Lerp(0.24f, 0.30f, t);
                    WritePixel(p, r, g, b);
                    break;
                }
                case 3: {  // 沙滩
                    WritePixel(p, Lerp(0.74f, 0.97f, t), Lerp(0.66f, 0.90f, t), Lerp(0.48f, 0.74f, t));
                    break;
                }
                case 4: {  // 岩石（暖浅灰，越亮越白；与 Terrain.hlsl 的岩崖色同一色系，不再发蓝发紫）
                    float v = Lerp(0.42f, 0.80f, t);
                    WritePixel(p, v * 0.99f, v * 0.97f, v * 0.95f);
                    break;
                }
                case 5: {  // 岩崖（略深一点的暖灰）
                    float v = Lerp(0.34f, 0.70f, t);
                    WritePixel(p, v * 0.98f, v * 0.95f, v * 0.93f);
                    break;
                }
                case 6: {  // 树冠：底部青绿 → 顶部亮黄绿
                    WritePixel(p, Lerp(0.20f, 0.82f, t), Lerp(0.55f, 0.92f, t), Lerp(0.26f, 0.38f, t));
                    break;
                }
                default: {  // 树皮：根部深、梢部浅
                    WritePixel(p, Lerp(0.28f, 0.58f, t), Lerp(0.20f, 0.46f, t), Lerp(0.15f, 0.36f, t));
                    break;
                }
            }
        }
    }
}

void RampBaker::Create(ID3D12Device* device, Uploader& uploader, DescriptorHeap& srvHeap, uint32_t srvIndex) {
    std::vector<uint8_t> pixels(static_cast<size_t>(kWidth) * kHeight * 4, 0);
    BuildPixels(pixels.data(), CelRampParams{});

    const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
    const D3D12_RESOURCE_DESC desc = Texture2DDesc(kWidth, kHeight, DXGI_FORMAT_R8G8B8A8_UNORM, 1);
    SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                             D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_texture)),
             "CreateCommittedResource(Ramp)");
    m_texture->SetName(L"StylizedRampLUT");
    uploader.UploadTexture2D(m_texture.Get(), pixels.data(), kWidth, kHeight, DXGI_FORMAT_R8G8B8A8_UNORM);
    m_created = true;

    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MostDetailedMip = 0;
    srv.Texture2D.MipLevels = 1;
    srv.Texture2D.PlaneSlice = 0;
    srv.Texture2D.ResourceMinLODClamp = 0.0f;
    device->CreateShaderResourceView(m_texture.Get(), &srv, srvHeap.Cpu(srvIndex));
    m_srvIndex = srvIndex;

    LogInfo("Ramp LUT 就绪：%ux%u RGBA8（Cel 3 阶 + 6 条材质渐变）", kWidth, kHeight);
}

void RampBaker::Rebuild(ID3D12Device* device, Uploader& uploader, const CelRampParams& cel) {
    (void)device;   // 纹理与 SRV 复用，只需重传像素
    if (!m_created || !m_texture) return;
    std::vector<uint8_t> pixels(static_cast<size_t>(kWidth) * kHeight * 4, 0);
    BuildPixels(pixels.data(), cel);
    // 旧纹理当前处于 PIXEL_SHADER_RESOURCE（各 Pass 以 SRV 采样）：Uploader 会先切回 COPY_DEST，
    // 拷贝完再切回 PIXEL_SHADER_RESOURCE；内部 Flush 等 GPU 完成，调用时机须在录制本帧命令之前。
    uploader.UploadTexture2D(m_texture.Get(), pixels.data(), kWidth, kHeight, DXGI_FORMAT_R8G8B8A8_UNORM,
                             D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    LogInfo("Ramp LUT 重烘：Cel %d 阶 / 柔边 %.2f / 暗部 %.2f", cel.steps, cel.softness, cel.floor);
}

void RampBaker::Destroy() {
    m_texture.Reset();
    m_srvIndex = 0;
    m_created = false;
}

}  // namespace si
