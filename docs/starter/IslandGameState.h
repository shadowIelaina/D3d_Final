#pragma once
// 共享游戏状态：由成员 C 维护，D 负责用 ImGui 展示，A/B 只读。
// 这是纯 C++ 数据层，不依赖 DirectX，便于单独调试。

#include "BuildableDefs.h"
#include <array>
#include <cmath>
#include <vector>

namespace Island
{
    struct BuildingInstance
    {
        uint32_t id = 0;
        BuildingType type = BuildingType::Hut;
        float x = 0.0f;
        float y = 0.0f;     // 由 Terrain::GetHeight(x, z) 贴地写入
        float z = 0.0f;
        float yaw = 0.0f;   // 弧度
        float produceTimer = 0.0f;
        bool enabled = true;
    };

    struct GameState
    {
        std::array<uint32_t, kResourceCount> resources = { 60, 40, 30 };
        std::vector<BuildingInstance> buildings;
        uint32_t nextBuildingId = 1;

        float dayTime = 0.25f;      // 0..1：0=午夜，0.25=清晨，0.5=正午，0.75=黄昏
        float daySpeed = 0.01f;     // 每秒推进量
        uint32_t dayCount = 1;

        // 建造预览状态（由 C 的拾取逻辑写入，A/B 用于显示幽灵模型）
        bool ghostVisible = false;
        BuildingType ghostType = BuildingType::Hut;
        float ghostX = 0.0f;
        float ghostY = 0.0f;
        float ghostZ = 0.0f;
        float ghostYaw = 0.0f;
        bool ghostValid = false;

        bool gameWon = false;
        bool toonEnabled = true;    // A 的写实/赛璐璐一键开关
        bool weatherRain = false;

        uint32_t GetResource(ResourceType r) const
        {
            return resources[static_cast<uint32_t>(r)];
        }

        uint32_t GetPopulationCap() const
        {
            uint32_t cap = 2;
            for (const auto& b : buildings)
                cap += GetBuildingDef(b.type).populationCap;
            return cap;
        }

        uint32_t GetBuildingCount(BuildingType t) const
        {
            uint32_t n = 0;
            for (const auto& b : buildings)
                if (b.type == t) ++n;
            return n;
        }

        bool CanAfford(Cost c) const
        {
            return resources[0] >= c.wood && resources[1] >= c.stone && resources[2] >= c.food;
        }

        void Pay(Cost c)
        {
            resources[0] -= c.wood;
            resources[1] -= c.stone;
            resources[2] -= c.food;
        }

        bool PlaceBuilding(BuildingType t, float x, float y, float z, float yaw, float minHeight = 0.5f)
        {
            if (buildings.size() >= kMaxBuildings || y < minHeight) return false;
            const BuildingDef& def = GetBuildingDef(t);
            if (!CanAfford(def.buildCost)) return false;

            // 与已有建筑做圆形防重叠
            for (const auto& b : buildings)
            {
                const BuildingDef& other = GetBuildingDef(b.type);
                const float minDist = def.footprintX + other.footprintX;
                const float dx = x - b.x;
                const float dz = z - b.z;
                if (dx * dx + dz * dz < minDist * minDist) return false;
            }

            Pay(def.buildCost);
            BuildingInstance inst;
            inst.id = nextBuildingId++;
            inst.type = t;
            inst.x = x;
            inst.y = y;
            inst.z = z;
            inst.yaw = yaw;
            buildings.push_back(inst);

            if (t == BuildingType::Lighthouse) gameWon = true;
            return true;
        }

        bool RemoveBuildingAt(float x, float z)
        {
            for (size_t i = 0; i < buildings.size(); ++i)
            {
                const BuildingDef& def = GetBuildingDef(buildings[i].type);
                const float dx = x - buildings[i].x;
                const float dz = z - buildings[i].z;
                if (dx * dx + dz * dz <= def.footprintX * def.footprintX)
                {
                    buildings.erase(buildings.begin() + static_cast<std::ptrdiff_t>(i));
                    return true;
                }
            }
            return false;
        }

        void Tick(float deltaSeconds)
        {
            dayTime += daySpeed * deltaSeconds;
            while (dayTime >= 1.0f)
            {
                dayTime -= 1.0f;
                ++dayCount;
            }

            for (auto& b : buildings)
            {
                const BuildingDef& def = GetBuildingDef(b.type);
                if (def.produceInterval <= 0.0f || !b.enabled) continue;
                b.produceTimer += deltaSeconds;
                if (b.produceTimer >= def.produceInterval)
                {
                    b.produceTimer -= def.produceInterval;
                    resources[0] += def.produce.wood;
                    resources[1] += def.produce.stone;
                    resources[2] += def.produce.food;
                }
            }
        }
    };
}
