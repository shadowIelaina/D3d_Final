#pragma once
// B3：海岛建筑、装饰与海面的程序化几何体。
// 所有模型底面锚定在 y=0，C 把 RenderItem 的 World 平移到 Terrain::GetHeight(x,z) 即可贴地。
// 子网格 key 与共享头文件 BuildableDefs.h 中的 meshKey 一一对应。

#include "../../Common/d3dUtil.h"
#include <memory>
#include <string>
#include <unordered_map>

namespace IslandAssets
{
    // 创建单个合并的 MeshGeometry（名为 "islandAssetGeo"），内含全部子网格。
    std::unique_ptr<MeshGeometry> BuildIslandAssetGeometry(
        ID3D12Device* device,
        DirectX::ResourceUploadBatch& uploadBatch);

    // 子网格 key -> MaterialLib 材质名，供 B3/B4 与 C 创建 RenderItem 时查询。
    const std::unordered_map<std::string, std::string>& GetSubmeshMaterialMap();

    const char* MaterialForSubmesh(const std::string& submeshKey);
}
