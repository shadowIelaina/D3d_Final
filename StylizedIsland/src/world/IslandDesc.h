#pragma once
// 岛描述（B-01）：assets/islands/island_XX.ini → IslandDesc，纯数据，不含 GPU / 渲染依赖。
//   · 现行硬编码首岛（seed 20261224 / worldSize 384 / 半径 192 / 日式神社风）已 1:1 导出到 island_01.ini
//   · 坐标一律世界米（XZ 平面），岛心由 center 平移；Terrain 仍是岛局部坐标（岛心在原点）
#include <cstdint>
#include <string>
#include <vector>

#include "world/IniDoc.h"
#include "world/Interactable.h"

namespace si {

// XZ 平面上的一个点（世界米）
struct IslandPoint {
    float x = 0.0f;
    float z = 0.0f;
};

// 地标（海图图钉 / 目标 / 发现状态的最小描述；B-02 的 IslandMapData 会消费它）
struct LandmarkDesc {
    std::string id;      // 形如 "torii_01"，日志与存档用
    std::string kind;    // "torii" / "well" / "dock" / "bridge" / "boat" / "beach" ...
    IslandPoint pos;
    float radius = 3.0f; // 交互/显形半径（米）
};

// B-09：收集物（走到半径内自动拾取；ini [collect.01] … [collect.08]）
struct CollectibleDesc {
    std::string id;       // 形如 "1_collect_01"，日志/存档用
    std::string name;     // 显示名（可空，空 = 用 id）
    IslandPoint pos;      // 世界坐标（XZ 平面，米，须在可走陆地上）
    float radius = 1.6f;  // 拾取半径（米，[collect.xx] radius 可覆盖）
};

// B-13：LandmarkDesc.kind → LandmarkPin.kind 的编码。0~7 与 C 侧标签表
// `src/ui/NavOverlay.cpp` 的 kLandmarkTags 顺序一一对应（山顶/码头/石灯/木桥/泉水/瞭望台/洞穴/神社）；
// 未知或空 kind 返回 kLandmarkKindUnknown，C 侧（kind >= 8）回退 UiText::TagMark「地标」。
inline constexpr uint8_t kLandmarkKindUnknown = 8;
uint8_t LandmarkKindToPinKind(const std::string& kind);

struct IslandDesc {
    uint32_t id = 0;
    std::string name;
    std::string style = "shrine";    // StylePack 名称（B-04）；CP0 只有 shrine
    uint32_t seed = 20261224u;       // 世界生成固定种子（玩法物理/UI 不得使用全局 rand）
    IslandPoint center;              // 岛心世界坐标
    float radius = 192.0f;           // 岛半径（陆地大致范围，米）
    float worldSize = 384.0f;        // 岛域边长（= Terrain::kWorldSize，米）
    IslandPoint dock;                // 码头（下船点）
    IslandPoint spawn;               // 出生点
    IslandPoint summit;              // 山顶（登顶判定中心）
    float summitRadius = 10.0f;      // B-11 登顶判定半径（米，[route] summit_radius）
    std::vector<std::string> summitRequires;   // B-11 登顶前必须完成的交互物 id（[route] summit_requires，逗号分隔）
    std::vector<LandmarkDesc> landmarks;
    std::vector<InteractableDesc> interactables;   // B-06 交互物列表
    std::vector<CollectibleDesc> collectibles;     // B-09 收集物列表（每岛 8 个）

    // 从已载入的 ini 读取；缺必需键（id / seed / radius / world_size）返回 false
    bool LoadFromIni(const IniDoc& ini);
    void LogSummary() const;
};

}  // namespace si
