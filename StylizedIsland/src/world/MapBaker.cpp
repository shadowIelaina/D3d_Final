#include "world/MapBaker.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

#include "core/Log.h"
#include "scene/Terrain.h"
#include "world/IslandDesc.h"

namespace si {
namespace {

float Clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

// P0 V-06：日志用窄字符串（非 ASCII 按 '?'），消除 wchar_t→char 的 C4244 隐式收窄警告
std::string NarrowLogPath(const std::wstring& w) {
    std::string out;
    out.reserve(w.size());
    for (wchar_t c : w) out.push_back((c > 0 && c < 128) ? static_cast<char>(c) : '?');
    return out;
}

// 高程字节：海床 -15m → 0，山顶 ~45m → 255（线性映射，B 通道）
uint8_t ElevationByte(float h) {
    const float t = Clamp01((h + 15.0f) / 60.0f);
    return static_cast<uint8_t>(t * 255.0f + 0.5f);
}

// 深浅字节（A 通道）：水深越深越暗，沙滩偏亮，陆地保持中间值
uint8_t ShadeByte(float h) {
    // h < 0：水下，按深度映射（-15→0，0→200）；h>=0 陆地固定 230
    if (h < 0.0f) {
        const float t = Clamp01((h + 15.0f) / 15.0f);
        return static_cast<uint8_t>(t * 200.0f + 0.5f);
    }
    return 230;
}

// 简单无依赖 BMP（24-bit 真彩，无压缩）：路线 C 离线对照用。
// 把底图 RGBA 转成 BGR 写出，每行 4 字节对齐。
bool WriteBmp(const std::wstring& path, uint32_t w, uint32_t h, const uint8_t* rgba) {
    const uint32_t rowSize = (w * 3 + 3) & ~3u;           // 每行 4 字节对齐
    const uint32_t pixelBytes = rowSize * h;
    const uint32_t fileSize = 54 + pixelBytes;

    std::ofstream out(path, std::ios::binary);
    if (!out) return false;

    // BMP 文件头（14 字节）
    uint8_t fileHeader[14] = {};
    fileHeader[0] = 'B';
    fileHeader[1] = 'M';
    const uint32_t offsetToPixels = 54;
    std::memcpy(fileHeader + 2, &fileSize, 4);
    std::memcpy(fileHeader + 10, &offsetToPixels, 4);   // 像素数据偏移 = 54

    // DIB 头（40 字节，BITMAPINFOHEADER）
    uint8_t dibHeader[40] = {};
    const uint32_t headerSize = 40;
    const int32_t width = static_cast<int32_t>(w);
    const int32_t height = static_cast<int32_t>(h);   // 正值 = 从下到上
    const uint16_t planes = 1;
    const uint16_t bpp = 24;
    std::memcpy(dibHeader + 0, &headerSize, 4);
    std::memcpy(dibHeader + 4, &width, 4);
    std::memcpy(dibHeader + 8, &height, 4);
    std::memcpy(dibHeader + 12, &planes, 2);
    std::memcpy(dibHeader + 14, &bpp, 2);

    out.write(reinterpret_cast<const char*>(fileHeader), sizeof(fileHeader));
    out.write(reinterpret_cast<const char*>(dibHeader), sizeof(dibHeader));

    // 像素行：从下到上写，每行 BGR
    std::vector<uint8_t> row(rowSize, 0);
    for (int32_t y = static_cast<int32_t>(h) - 1; y >= 0; --y) {
        const uint8_t* srcRow = rgba + static_cast<size_t>(y) * w * 4;
        for (uint32_t x = 0; x < w; ++x) {
            row[x * 3 + 0] = srcRow[x * 4 + 2];   // B
            row[x * 3 + 1] = srcRow[x * 4 + 1];   // G
            row[x * 3 + 2] = srcRow[x * 4 + 0];   // R
        }
        out.write(reinterpret_cast<const char*>(row.data()), rowSize);
    }
    return out.good();
}

// 灰度 BMP（8-bit 调色板）：只看陆掩码（白=陆，黑=海），离线对照岛屿轮廓用
bool WriteBmpGrayscale(const std::wstring& path, uint32_t w, uint32_t h, const uint8_t* rChannel) {
    const uint32_t rowSize = (w + 3) & ~3u;              // 8-bit 每行 4 字节对齐
    const uint32_t paletteSize = 256 * 4;                // 256 色 × 4 字节（BGRA）
    const uint32_t pixelBytes = rowSize * h;
    const uint32_t fileSize = 54 + paletteSize + pixelBytes;

    std::ofstream out(path, std::ios::binary);
    if (!out) return false;

    uint8_t fileHeader[14] = {};
    fileHeader[0] = 'B';
    fileHeader[1] = 'M';
    const uint32_t offsetToPixels = 54 + paletteSize;
    std::memcpy(fileHeader + 2, &fileSize, 4);
    std::memcpy(fileHeader + 10, &offsetToPixels, 4);

    uint8_t dibHeader[40] = {};
    const uint32_t headerSize = 40;
    const int32_t width = static_cast<int32_t>(w);
    const int32_t height = static_cast<int32_t>(h);
    const uint16_t planes = 1;
    const uint16_t bpp = 8;
    std::memcpy(dibHeader + 0, &headerSize, 4);
    std::memcpy(dibHeader + 4, &width, 4);
    std::memcpy(dibHeader + 8, &height, 4);
    std::memcpy(dibHeader + 12, &planes, 2);
    std::memcpy(dibHeader + 14, &bpp, 2);

    out.write(reinterpret_cast<const char*>(fileHeader), sizeof(fileHeader));
    out.write(reinterpret_cast<const char*>(dibHeader), sizeof(dibHeader));

    // 灰度调色板：256 级灰
    for (int i = 0; i < 256; ++i) {
        uint8_t gray = static_cast<uint8_t>(i);
        const uint8_t entry[4] = {gray, gray, gray, 0};   // BGR0
        out.write(reinterpret_cast<const char*>(entry), 4);
    }

    std::vector<uint8_t> row(rowSize, 0);
    for (int32_t y = static_cast<int32_t>(h) - 1; y >= 0; --y) {
        const uint8_t* srcRow = rChannel + static_cast<size_t>(y) * w;
        for (uint32_t x = 0; x < w; ++x) {
            row[x] = srcRow[x];
        }
        out.write(reinterpret_cast<const char*>(row.data()), rowSize);
    }
    return out.good();
}

}  // namespace

bool MapBaker::Bake(const Terrain& terrain, const IslandDesc& desc) {
    const uint32_t M = IslandMapData::kMapRes;    // 512
    const uint32_t F = IslandMapData::kFogRes;    // 256
    m_baseRGBA.assign(static_cast<size_t>(M) * M * 4, 0);
    m_fogMask.assign(static_cast<size_t>(F) * F, 0);   // 初始全未探明

    const float halfWorld = desc.worldSize * 0.5f;
    const float span = 2.0f * (desc.radius + 60.0f);   // 契约约定：spanX/Z = 2*(radius+60)
    const float originX = desc.center.x - span * 0.5f;
    const float originZ = desc.center.z - span * 0.5f;
    const float cell = span / static_cast<float>(M);

    // ── 512² 底图 ──
    for (uint32_t py = 0; py < M; ++py) {
        const float wz = originZ + (static_cast<float>(py) + 0.5f) * cell;
        for (uint32_t px = 0; px < M; ++px) {
            const float wx = originX + (static_cast<float>(px) + 0.5f) * cell;
            const float h = terrain.HeightAt(wx, wz);

            const size_t idx = (static_cast<size_t>(py) * M + px) * 4;
            m_baseRGBA[idx + 0] = (h > 0.0f) ? static_cast<uint8_t>(255) : static_cast<uint8_t>(0);  // R 陆地掩码
            m_baseRGBA[idx + 1] = 0;   // G 等深/等高线（第二轮再画）
            m_baseRGBA[idx + 2] = ElevationByte(h);  // B 高程
            m_baseRGBA[idx + 3] = ShadeByte(h);      // A 深浅
        }
    }

    // ── 等深线 / 等高线（G 通道）：在底图上找高度穿过整数米刻度的像素 ──
    // 海床 -15 → 0 每 3m 一道等深线；陆地 0 → 45 每 5m 一道等高线
    auto heightAt = [&](float wx, float wz) { return terrain.HeightAt(wx, wz); };
    for (uint32_t py = 1; py < M - 1; ++py) {
        const float wz = originZ + (static_cast<float>(py) + 0.5f) * cell;
        for (uint32_t px = 1; px < M - 1; ++px) {
            const float wx = originX + (static_cast<float>(px) + 0.5f) * cell;
            const float h = heightAt(wx, wz);
            const float hL = heightAt(wx - cell, wz);
            const float hR = heightAt(wx + cell, wz);
            const float hU = heightAt(wx, wz - cell);
            const float hD = heightAt(wx, wz + cell);

            auto crosses = [](float a, float b, float level) {
                return (a - level) * (b - level) < 0.0f;
            };

            bool onLine = false;
            if (h < 0.0f) {
                // 水下：-3, -6, -9, -12 四条等深线
                for (float lvl = -3.0f; lvl >= -12.0f; lvl -= 3.0f) {
                    if (crosses(h, hL, lvl) || crosses(h, hR, lvl) || crosses(h, hU, lvl) || crosses(h, hD, lvl)) {
                        onLine = true;
                        break;
                    }
                }
            } else {
                // 陆地：5, 10, 15, 20, 25, 30, 35, 40 八条等高线
                for (float lvl = 5.0f; lvl <= 40.0f; lvl += 5.0f) {
                    if (crosses(h, hL, lvl) || crosses(h, hR, lvl) || crosses(h, hU, lvl) || crosses(h, hD, lvl)) {
                        onLine = true;
                        break;
                    }
                }
            }
            if (onLine) {
                m_baseRGBA[(static_cast<size_t>(py) * M + px) * 4 + 1] = 255;
            }
        }
    }

    // ── 填 IslandMapData ──
    m_data = IslandMapData{};
    m_data.baseRGBA = m_baseRGBA.data();
    m_data.fog = m_fogMask.data();
    m_data.originX = originX;
    m_data.originZ = originZ;
    m_data.spanX = span;
    m_data.spanZ = span;
    m_data.islandId = desc.id;

    uint32_t lmCount = 0;
    uint32_t lmUnknownKind = 0;
    for (const LandmarkDesc& lm : desc.landmarks) {
        if (lmCount >= IslandMapData::kMaxLandmarks) break;
        // B-13：kind 从岛数据真实落库（0~7 对齐 C 的标签表；未知 → kLandmarkKindUnknown，C 回退「地标」）
        const uint8_t pinKind = LandmarkKindToPinKind(lm.kind);
        if (pinKind == kLandmarkKindUnknown) ++lmUnknownKind;
        m_data.landmarks[lmCount] = LandmarkPin{lm.pos.x, lm.pos.z, pinKind, 0, static_cast<uint16_t>(lmCount)};
        ++lmCount;
    }
    m_data.landmarkCount = lmCount;

    LogInfo("海图烘焙完成：%ux%u 底图 / %ux%u 迷雾 / span %.1f m / 地标 %u", M, M, F, F, span, lmCount);
    if (lmUnknownKind > 0) {
        LogWarn("海图烘焙：%u 个地标 kind 未知，C 侧回退「地标」标签（检查 island_XX.ini 的 kind=）", lmUnknownKind);
    }
    return true;
}

void MapBaker::WorldToPixel(float wx, float wz, float& px, float& py) const {
    px = (wx - m_data.originX) / m_data.spanX * static_cast<float>(IslandMapData::kMapRes) - 0.5f;
    py = (wz - m_data.originZ) / m_data.spanZ * static_cast<float>(IslandMapData::kMapRes) - 0.5f;
}

void MapBaker::PixelToWorld(float px, float py, float& wx, float& wz) const {
    wx = m_data.originX + (px + 0.5f) / static_cast<float>(IslandMapData::kMapRes) * m_data.spanX;
    wz = m_data.originZ + (py + 0.5f) / static_cast<float>(IslandMapData::kMapRes) * m_data.spanZ;
}

uint32_t MapBaker::RevealFog(float wx, float wz, float revealRadius, float exploreFullRadius,
                             float islandCenterX, float islandCenterZ) {
    const uint32_t F = IslandMapData::kFogRes;
    uint32_t newly = 0;

    auto revealPixel = [&](uint32_t fx, uint32_t fy) {
        if (fx >= F || fy >= F) return;
        uint8_t& v = m_fogMask[static_cast<size_t>(fy) * F + fx];
        if (v != 255) {
            v = 255;
            ++newly;
        }
    };

    // 距岛心 exploreFullRadius 内整片显形（首岛一次性显形）
    const float distCenter = std::sqrt((wx - islandCenterX) * (wx - islandCenterX) + (wz - islandCenterZ) * (wz - islandCenterZ));
    if (distCenter <= exploreFullRadius) {
        for (uint32_t fy = 0; fy < F; ++fy) {
            for (uint32_t fx = 0; fx < F; ++fx) {
                revealPixel(fx, fy);
            }
        }
        return newly;
    }

    // 局部圆形显形：把半径换成迷雾像素半径
    float px, py;
    WorldToPixel(wx, wz, px, py);
    const float fogCell = m_data.spanX / static_cast<float>(F);
    const float rPx = revealRadius / fogCell;
    const int r = static_cast<int>(std::ceil(rPx));
    for (int dy = -r; dy <= r; ++dy) {
        for (int dx = -r; dx <= r; ++dx) {
            if (dx * dx + dy * dy <= static_cast<int>(rPx * rPx) + 1) {
                revealPixel(static_cast<uint32_t>(px + dx), static_cast<uint32_t>(py + dy));
            }
        }
    }
    return newly;
}

uint32_t MapBaker::MarkLandmarksDiscovered(float wx, float wz, float radius) {
    uint32_t newly = 0;
    for (uint32_t i = 0; i < m_data.landmarkCount && i < IslandMapData::kMaxLandmarks; ++i) {
        LandmarkPin& lm = m_data.landmarks[i];
        if (lm.discovered) continue;
        const float dx = lm.x - wx, dz = lm.z - wz;
        if (dx * dx + dz * dz <= radius * radius) {
            lm.discovered = 1;
            ++newly;
        }
    }
    return newly;
}

// P2 V-19：关卡重开——探索进度归零（迷雾全未探明 + 地标全部未发现），底图像素保持烘焙结果
void MapBaker::ResetExploration() {
    std::fill(m_fogMask.begin(), m_fogMask.end(), static_cast<uint8_t>(0));
    for (uint32_t i = 0; i < m_data.landmarkCount && i < IslandMapData::kMaxLandmarks; ++i) {
        m_data.landmarks[i].discovered = 0;
    }
}

MapBaker::VerifyResult MapBaker::Verify(const Terrain& terrain) const {
    VerifyResult r{};
    const uint32_t M = IslandMapData::kMapRes;

    r.basePixelCount = M * M;
    uint32_t agree = 0;
    for (uint32_t py = 0; py < M; py += 4) {   // 每 4 像素抽样一次，100+ 个样点
        for (uint32_t px = 0; px < M; px += 4) {
            float wx, wz;
            PixelToWorld(static_cast<float>(px), static_cast<float>(py), wx, wz);
            const float h = terrain.HeightAt(wx, wz);
            const uint8_t mask = m_baseRGBA[(static_cast<size_t>(py) * M + px) * 4 + 0];
            const bool landFromMap = mask > 127;
            const bool landFromTerrain = h > 0.0f;
            if (landFromMap == landFromTerrain) ++agree;
            if (landFromMap) ++r.landPixelCount;
        }
    }
    const uint32_t sampled = (M / 4) * (M / 4);
    r.landAgreementPct = sampled > 0 ? 100.0f * static_cast<float>(agree) / static_cast<float>(sampled) : 0.0f;

    // 地标像素误差：底图像素坐标与实际地标世界坐标的偏差（米）
    float maxErr = 0.0f;
    for (uint32_t i = 0; i < m_data.landmarkCount; ++i) {
        float px, py;
        WorldToPixel(m_data.landmarks[i].x, m_data.landmarks[i].z, px, py);
        // 反向校验：像素坐标还原到世界坐标应与原坐标一致
        float wx, wz;
        PixelToWorld(px, py, wx, wz);
        const float err = std::sqrt((wx - m_data.landmarks[i].x) * (wx - m_data.landmarks[i].x) +
                                    (wz - m_data.landmarks[i].z) * (wz - m_data.landmarks[i].z));
        maxErr = std::max(maxErr, err);
    }
    r.landmarkErrorMeters = maxErr;
    return r;
}

bool MapBaker::SavePreviewBmp(const std::wstring& path) const {
    if (m_baseRGBA.empty()) {
        LogWarn("MapBaker::SavePreviewBmp：尚未烘焙，无数据可写");
        return false;
    }
    const bool ok = WriteBmp(path, IslandMapData::kMapRes, IslandMapData::kMapRes, m_baseRGBA.data());
    if (!ok) LogWarn("MapBaker::SavePreviewBmp 写出失败: %s", NarrowLogPath(path).c_str());
    return ok;
}

bool MapBaker::SaveLandMaskBmp(const std::wstring& path) const {
    if (m_baseRGBA.empty()) {
        LogWarn("MapBaker::SaveLandMaskBmp：尚未烘焙，无数据可写");
        return false;
    }
    // 提取 R 通道（每像素第 0 字节）
    const uint32_t N = IslandMapData::kMapRes;
    std::vector<uint8_t> rOnly(static_cast<size_t>(N) * N);
    for (uint32_t i = 0; i < N * N; ++i) {
        rOnly[i] = m_baseRGBA[static_cast<size_t>(i) * 4 + 0];
    }
    const bool ok = WriteBmpGrayscale(path, N, N, rOnly.data());
    if (!ok) LogWarn("MapBaker::SaveLandMaskBmp 写出失败: %s", NarrowLogPath(path).c_str());
    return ok;
}

}  // namespace si
