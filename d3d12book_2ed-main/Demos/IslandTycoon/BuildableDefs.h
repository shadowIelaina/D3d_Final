#pragma once
// 共享配置表：由成员 C 维护，其他成员只读。
// 若需增删建筑/资源，先在全组同步后再改本文件。

#include <cstdint>

namespace Island
{
    constexpr uint32_t kResourceCount = 3;
    constexpr uint32_t kBuildingCount = 6;
    constexpr uint32_t kMaxBuildings = 128;

    enum class ResourceType : uint32_t
    {
        Wood = 0,
        Stone = 1,
        Food = 2,
        Count = kResourceCount
    };

    enum class BuildingType : uint32_t
    {
        Hut = 0,         // 小屋：提升人口上限
        LumberCamp = 1,  // 伐木场：产木材
        Quarry = 2,      // 采石场：产石头
        Farm = 3,        // 农田：产食物
        Dock = 4,        // 码头：产食物
        Lighthouse = 5,  // 灯塔：通关目标建筑
        Count = kBuildingCount
    };

    struct Cost
    {
        uint32_t wood = 0;
        uint32_t stone = 0;
        uint32_t food = 0;
    };

    struct BuildingDef
    {
        BuildingType type;
        const char* name;
        const char* meshKey;        // 成员 B 在 MeshGen 中注册的几何体 key
        Cost buildCost;
        float footprintX;           // 占用半径（世界单位，用于防重叠与拾取）
        float footprintZ;
        float produceInterval;      // 秒；0 表示不产出
        Cost produce;               // 每次产出
        uint32_t populationCap;     // 提供的人口上限增量
        const char* desc;
    };

    inline const BuildingDef& GetBuildingDef(BuildingType t)
    {
        static const BuildingDef kTable[kBuildingCount] =
        {
            { BuildingType::Hut,        "小屋",   "hut",        { 10,  5,  0 }, 2.6f, 2.6f,  0.0f, { 0, 0, 0 }, 4, "提供 4 点人口上限" },
            { BuildingType::LumberCamp, "伐木场", "lumberCamp", { 15,  0,  5 }, 3.2f, 3.2f,  6.0f, { 4, 0, 0 }, 0, "每 6 秒产出 4 木材" },
            { BuildingType::Quarry,     "采石场", "quarry",     { 20,  0,  8 }, 3.2f, 3.2f,  8.0f, { 0, 3, 0 }, 0, "每 8 秒产出 3 石头" },
            { BuildingType::Farm,       "农田",   "farm",       {  8,  4,  0 }, 3.6f, 3.6f,  7.0f, { 0, 0, 4 }, 0, "每 7 秒产出 4 食物" },
            { BuildingType::Dock,       "码头",   "dock",       { 25, 12,  0 }, 4.0f, 2.5f,  9.0f, { 0, 0, 6 }, 0, "每 9 秒产出 6 食物" },
            { BuildingType::Lighthouse, "灯塔",   "lighthouse", { 40, 30, 20 }, 3.0f, 3.0f,  0.0f, { 0, 0, 0 }, 0, "建成即达成通关目标" }
        };
        const uint32_t idx = static_cast<uint32_t>(t);
        return kTable[idx < kBuildingCount ? idx : 0];
    }

    inline const char* ResourceName(ResourceType r)
    {
        static const char* kNames[kResourceCount] = { "木材", "石头", "食物" };
        const uint32_t idx = static_cast<uint32_t>(r);
        return kNames[idx < kResourceCount ? idx : 0];
    }
}
