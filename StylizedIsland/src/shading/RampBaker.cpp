#include "shading/RampBaker.h"

#include <cmath>
#include <vector>

#include "core/DescriptorHeap.h"
#include "core/Log.h"
#include "core/Uploader.h"
#include "world/StylePack.h"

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
    // B-04：风格包为空时回退 shrine 默认值（保证与原硬编码逐字节一致）
    const StylePack st = m_style != nullptr ? *m_style : StylePack::Shrine();
    const auto grad = [&](uint8_t* p, const GradientRow& g, float t) {
        WritePixel(p,
                   Lerp(g.rgbBottom[0], g.rgbTop[0], t),
                   Lerp(g.rgbBottom[1], g.rgbTop[1], t),
                   Lerp(g.rgbBottom[2], g.rgbTop[2], t));
    };

    for (uint32_t x = 0; x < kWidth; ++x) {
        const float t = static_cast<float>(x) / static_cast<float>(kWidth - 1);

        for (uint32_t row = 0; row < kHeight; ++row) {
            uint8_t* p = rgba + (static_cast<size_t>(row) * kWidth + x) * 4;

            switch (row) {
                case 0: {  // Cel 三级色阶（V-23）：R 亮部 / G 阴影部 / B 闭塞暗部
                    const CelRamp& c = st.cel;
                    // R：亮部（原三阶，直射光走这条，亮部观感与改前逐通道一致）
                    float lit = c.baseLuminance;
                    lit += c.step1Amp * SoftStep(t, c.step1Pos, 0.0f, c.step1Soft);
                    lit += c.step2Amp * SoftStep(t, c.step2Pos, 0.0f, c.step2Soft);
                    lit += c.step3Amp * SoftStep(t, c.step3Pos, 0.0f, c.step3Soft);
                    // G：阴影部（在 CSM 影内部还能再分出两档，阴影里也有转折）
                    float shade = c.shadeBase;
                    shade += c.shadeStep1Amp * SoftStep(t, c.shadeStep1Pos, 0.0f, c.shadeStep1Soft);
                    shade += c.shadeStep2Amp * SoftStep(t, c.shadeStep2Pos, 0.0f, c.shadeStep2Soft);
                    // B：闭塞暗部（最暗一档；背光 + 被遮挡时才用，不压黑普通阴影）
                    float occ = c.occBase;
                    occ += c.occStep1Amp * SoftStep(t, c.occStep1Pos, 0.0f, c.occStep1Soft);
                    occ += c.occStep2Amp * SoftStep(t, c.occStep2Pos, 0.0f, c.occStep2Soft);
                    WritePixel(p, lit, shade, occ);
                    break;
                }
                case 1: grad(p, st.water, t); break;    // 海水深度
                case 2: grad(p, st.grass, t); break;   // 草地纵向
                case 3: grad(p, st.beach, t); break;   // 沙滩
                case 4: grad(p, st.rock, t); break;    // 岩石
                case 5: grad(p, st.cliff, t); break;   // 岩崖
                case 6: grad(p, st.canopy, t); break;  // 树冠
                default: grad(p, st.bark, t); break;   // 树皮
            }
        }
    }
}

void RampBaker::SetStyle(const StylePack& style) {
    m_style = &style;   // 调用方保证 style 生命周期覆盖后续 Create（通常存在 WorldRuntime/Renderer 里）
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
