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

// 批次32：支线敌人「蓝色史莱姆」（[slime.01] …）——摆在支线环岛巡礼路面上的可选讨伐目标，
//   击败掉灵珠奖励；不参与主线门链/登顶/收集计数（不影响 8/8 收集与 flow）。
struct SlimeDesc {
    std::string id;       // 形如 "slime_01"，日志用
    IslandPoint pos;      // 世界坐标（XZ 平面，米）
    int hp = 2;           // 需要命中的刀数
};

// B-13：LandmarkDesc.kind → LandmarkPin.kind 的编码。0~7 与 C 侧标签表
// `src/ui/NavOverlay.cpp` 的 kLandmarkTags 顺序一一对应（山顶/码头/石灯/木桥/泉水/瞭望台/洞穴/神社）；
// 未知或空 kind 返回 kLandmarkKindUnknown，C 侧（kind >= 8）回退 UiText::TagMark「地标」。
inline constexpr uint8_t kLandmarkKindUnknown = 8;
uint8_t LandmarkKindToPinKind(const std::string& kind);

// 批次2：跳跃平台（断桥桥面 / 跳台石台）——WorldRuntime::QuerySurface 的覆盖层，
//   顶面 = pos 处地形高度 + rise；脚点落在 footprint 内即可站立（顶面平，坡度视为可走）。
//   kind 只决定视觉网格："deck" → bridge_deck（断桥桥面）、其余 → jump_step（跳台石台）。
struct JumpPadDesc {
    std::string id;            // 形如 "1_jump_01"，日志用
    std::string kind = "step"; // "deck" / "step"
    IslandPoint pos;           // 平台中心（世界米）
    float rise = 0.9f;         // 顶面高出 pos 处地形的高度（米）
    float halfX = 1.2f;        // 半长（局部 +x，米；俯视 footprint = 2·halfX × 2·halfZ）
    float halfZ = 1.2f;        // 半宽（局部 +z，米）
    float yaw = 0.0f;          // 局部朝向（弧度；局部 +z = (sin yaw, cos yaw)）
    float topY = 0.0f;         // 运行时由 BuildIslandCpu 预计算（terrain.HeightAt(pos) + rise）
};

// 批次7：奖励支线（[side.01] … [side.NN] path = 折线）——与主线同口径地形雕刻（台地+踩实土路），
//   不参与灯笼线/主线引导；只放难跳/连跳与收集奖励（不设必经门）。
struct SideTrailDesc {
    std::string id;
    std::vector<IslandPoint> path;
};

// 批次7：断崖地裂（[gully.01] … [gully.NN] a/b = 端点、half_width/blend/depth/taper_a/taper_b）——
//   地形在主线断桥处下挖的深沟，供「必过简单跳」跨越。
struct GullyDesc {
    std::string id;
    IslandPoint a;
    IslandPoint b;
    float halfWidth = 1.05f;
    float blend = 0.45f;
    float depth = 3.2f;
    float taperA = 7.0f;
    float taperB = 0.8f;
};

// 批次8：推块机关门（[barrier.01] … [barrier.NN]）——横挡主线的「参道石门」：
//   a/b 为横跨路面的门体两端点（门宽 = |b-a|，门高 height）；unlock_by 指向的交互物（推块）进入槽位
//   （Done）之前，门体挡路（WorldRuntime::CollidesInteractable）；入槽后石门沉入地下 → 前方道路解锁。
struct BarrierDesc {
    std::string id;
    IslandPoint a;
    IslandPoint b;
    float height = 2.6f;
    bool sideBlock = false;  // 批次28：支线防漏石障（不在主线上，只堵支线↔主线捷径；verify-route 按支线阻断校验）
    std::string unlockBy;    // 解锁所需交互物 id（须为 Push/Break）
    uint16_t unlockIdx = 0;  // 运行时解析（交互物下标）
    bool unlockIdxValid = false;
};

// 批次30：四岬观景凉亭（[pavilion.01]…）——可走上去的高台：方形台面 + 正前方楼梯坡道，
//   floorY = 地形高度(pos)+rise；楼梯从台缘沿局部 +z 向下延伸 stairLen，可徒步拾级而上，不占支线土路。
struct PavilionDesc {
    std::string id;
    IslandPoint pos;
    float yaw = 0.0f;          // 局部 +z 指向楼梯朝向（一般朝支线土路）
    float rise = 2.4f;         // 台面高出地形高度
    float halfW = 4.0f;        // 台面半宽（局部 x）
    float halfD = 4.0f;        // 台面半深（局部 z）
    float stairHalfW = 1.4f;   // 楼梯半宽
    float stairLen = 3.6f;     // 楼梯沿局部 +z 从台缘外伸长度
    float floorY = 0.0f;       // 运行时预计算（梯底地形高度 + rise）
    float baseY = 0.0f;        // 运行时预计算（楼梯底端所在地形高度 = 凉亭网格原点）
};

// 批次2：参道灯笼线（[guide]）——沿折线每 spacing 米摆一对装饰石灯笼（小号 + 常亮发光罩，
//   与唯一可交互的大石灯外观区分）；距任一跳跃平台 12 m 内自动加密为 jumpSpacing（间距变密 = 跳跃提示）。
struct GuideDesc {
    std::vector<IslandPoint> path;   // 参道折线顶点（世界米，≥2 个才生效）
    float spacing = 13.0f;           // 常规灯笼对间距（米）
    float jumpSpacing = 8.0f;        // 跳跃段加密间距（米）
};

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
    std::vector<std::string> flowOrder;        // 环岛门链：GameFlow 顺序推进的交互物 id（[route] flow，逗号分隔；空 = 旧行为按 kind 分批）
    std::vector<LandmarkDesc> landmarks;
    std::vector<InteractableDesc> interactables;   // B-06 交互物列表
    std::vector<CollectibleDesc> collectibles;     // B-09 收集物列表（每岛 8 个）
    std::vector<JumpPadDesc> jumpPads;             // 批次2：跳跃平台（断桥桥面/跳台石台）
    GuideDesc guide;                               // 批次2：参道灯笼线（path = 主线折线：雕刻/灯笼/主线审计共用）
    std::vector<SideTrailDesc> sideTrails;         // 批次7：奖励支线（可选，难跳/收集）
    std::vector<GullyDesc> gullies;                // 批次7：断崖地裂（主线必过跳的地形缺口）
    std::vector<BarrierDesc> barriers;             // 批次8：推块机关门（入槽后开启的路障）
    std::vector<PavilionDesc> pavilions;           // 批次30：四岬观景凉亭（可行走高台 + 楼梯）
    std::vector<SlimeDesc> slimes;                 // 批次32：支线蓝色史莱姆（击败掉灵珠奖励）

    // 从已载入的 ini 读取；缺必需键（id / seed / radius / world_size）返回 false
    bool LoadFromIni(const IniDoc& ini);
    void LogSummary() const;
};

}  // namespace si
