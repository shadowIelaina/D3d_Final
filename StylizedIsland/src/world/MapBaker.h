#pragma once
// 海图烘焙（B-02）：从 Terrain 的 CPU 高度场 + IslandDesc 地标，生成给路线 C 消费的 IslandMapData。
//   · 512² RGBA8 底图：R=陆地掩码 / G=等深/等高线稿 / B=高程 / A=深浅（水下/沙滩/陆地）
//   · 256² R8 迷雾掩码（初始全 0 = 未探明，随探索 RevealFog）
//   · 坐标约定与 GameContract.h 一致：底图原点(像素 0,0) = 世界 (originX, originZ)，x 向右 +X，y 向下 +Z
// 纯 CPU，不建 GPU；烘焙结果由 WorldRuntime 持有并按 IslandMapData 视图暴露给 A（转交 C）。
#include <cstdint>
#include <string>
#include <vector>

#include "gameplay/GameContract.h"

namespace si {

class Terrain;
struct IslandDesc;

class MapBaker {
public:
    // 从地形 + 岛描述烘焙整张海图；失败返回 false（日志已打原因）
    bool Bake(const Terrain& terrain, const IslandDesc& desc);

    // 视图（烘焙后一直有效，WorldRuntime 持有 this）
    const IslandMapData& Data() const { return m_data; }
    const std::vector<uint8_t>& BaseRGBA() const { return m_baseRGBA; }
    const std::vector<uint8_t>& FogMask() const { return m_fogMask; }

    // 迷雾探索：把以 (wx,wz) 为中心、半径 revealRadius 内的像素置为 255（已探明）；
    // 距岛心 exploreFullRadius 内的整片底图直接显形（首岛一次性显形用）。返回本轮新探明像素数
    uint32_t RevealFog(float wx, float wz, float revealRadius, float exploreFullRadius, float islandCenterX,
                       float islandCenterZ);

    // P1 V-10：把 (wx,wz) 半径内尚未发现的地标标记 discovered=1，返回新发现数
    uint32_t MarkLandmarksDiscovered(float wx, float wz, float radius);

    // P2 V-19：关卡重开——迷雾掩码回到全未探明、地标发现标记清零（底图本身不重烘焙）
    void ResetExploration();

    // 把底图导出为 BMP 供离线对照（路线 C 开工前的视觉验收）；失败返回 false
    // 注意：不写 PNG（需 zlib）；BMP 无压缩、零依赖，Windows 直接可打开
    bool SavePreviewBmp(const std::wstring& path) const;

    // 灰度 BMP：只看 R 通道陆掩码（白=陆，黑=海），对照岛屿轮廓用
    bool SaveLandMaskBmp(const std::wstring& path) const;
    // 像素 ↔ 世界（与 GameContract.h 注释一致）
    void WorldToPixel(float wx, float wz, float& px, float& py) const;
    void PixelToWorld(float px, float py, float& wx, float& wz) const;

    // 自检：返回陆地掩码与高度场抽样一致率（0..100%）、地标像素误差（米），供 --dump-world 打印
    struct VerifyResult {
        float landAgreementPct = 0.0f;
        float landmarkErrorMeters = 0.0f;
        uint32_t basePixelCount = 0;
        uint32_t landPixelCount = 0;
    };
    VerifyResult Verify(const Terrain& terrain) const;

private:
    uint8_t HeightToElevationByte(float h) const;   // 高程 → 0..255（海床 -15 → 山顶 ~45 线性映射）
    uint8_t DepthToShadeByte(float h) const;       // 深浅 → 0..255（水下深 → 沙滩 → 陆地）
    uint8_t CoastLineByte(float h, float hLeft, float hRight, float hUp, float hDown) const;  // 等深/等高线

    IslandMapData m_data{};
    std::vector<uint8_t> m_baseRGBA;   // 512*512*4
    std::vector<uint8_t> m_fogMask;    // 256*256
};

}  // namespace si
