#include "shading/RampBaker.h"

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

}  // namespace

void RampBaker::BuildPixels(uint8_t* rgba) {
    for (uint32_t x = 0; x < kWidth; ++x) {
        const float t = static_cast<float>(x) / static_cast<float>(kWidth - 1);

        for (uint32_t row = 0; row < kHeight; ++row) {
            uint8_t* p = rgba + (static_cast<size_t>(row) * kWidth + x) * 4;

            switch (row) {
                case 0: {  // Cel 色阶：3 阶，暗部 0.34 起步（配合环境光抬升）
                    float v = 0.34f;
                    v += 0.30f * SoftStep(t, 0.36f, 0.0f, 0.035f);
                    v += 0.28f * SoftStep(t, 0.66f, 0.0f, 0.030f);
                    v += 0.08f * SoftStep(t, 0.93f, 0.0f, 0.020f);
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
    BuildPixels(pixels.data());

    const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
    const D3D12_RESOURCE_DESC desc = Texture2DDesc(kWidth, kHeight, DXGI_FORMAT_R8G8B8A8_UNORM, 1);
    SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                             D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_texture)),
             "CreateCommittedResource(Ramp)");
    m_texture->SetName(L"StylizedRampLUT");
    uploader.UploadTexture2D(m_texture.Get(), pixels.data(), kWidth, kHeight, DXGI_FORMAT_R8G8B8A8_UNORM);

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

void RampBaker::Destroy() {
    m_texture.Reset();
    m_srvIndex = 0;
}

}  // namespace si
