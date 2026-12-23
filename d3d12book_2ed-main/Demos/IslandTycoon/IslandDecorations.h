#pragma once
// B5：按地形高度与坡度自动撒椰树/岩石，输出 InstanceData 列表供实例化绘制。

#include "Terrain.h"
#include <vector>

namespace IslandDecorations
{
    struct PlacementResult
    {
        std::vector<InstanceData> palms;
        std::vector<InstanceData> rocks;
    };

    // palmMatIndex / rockMatIndex 在 MaterialLib::Init 之后传入。
    // 自动避开海面、陡坡与岛屿中心半径 18 的建造广场。
    PlacementResult Generate(const Terrain& terrain,
                             uint32_t palmMatIndex,
                             uint32_t rockMatIndex,
                             uint32_t seed = 20261223);
}
