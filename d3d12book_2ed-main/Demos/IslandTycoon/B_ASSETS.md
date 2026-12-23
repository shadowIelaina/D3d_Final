# B 部分资产对接说明（给 A / C / D）

## 地形
- 高度图：`Textures/terrain/island_513.raw`（513×513，16-bit 小端，`HeightScale=60`、`HeightOffset=-18`、`CellSpacing=0.5`）
- 世界范围：约 `[-128, 128]` × `[-128, 128]`；海平面 `y = 0`，中心最高约 `42`
- 三层材质顺序：`terrainlayer1`(沙滩) → `terrainlayer0`(草地) → `terrainlayer2`(岩石)，混合贴图 `Textures/terrain/blendmap_island.dds`（G=草地、B=岩石）
- C 贴地直接用 `mTerrain->GetHeight(x, z)`；建议建造要求 `y > 0.5f` 且坡度平缓

## 几何体：`mGeometries["islandAssetGeo"]`
全部模型底面锚定在 `y = 0`，`IndexFormat = R32_UINT`。

| submesh key | 对应建筑（BuildableDefs.h） | 推荐材质名 |
|---|---|---|
| `hut` | `BuildingType::Hut` | `islandHut` |
| `lumberCamp` | `BuildingType::LumberCamp` | `islandWood` |
| `quarry` | `BuildingType::Quarry` | `islandStone` |
| `farm` | `BuildingType::Farm` | `islandFarm` |
| `dock` | `BuildingType::Dock` | `islandWood` |
| `lighthouse` | `BuildingType::Lighthouse` | `islandLighthouse` |
| `palm` | 装饰（实例化） | `islandPalm` |
| `rock` | 装饰（实例化） | `islandStone` |
| `waterSurface` | 海面（y=0，600×600） | `islandWater` |

查询函数：`IslandAssets::MaterialForSubmesh(key)` 与 `IslandAssets::GetSubmeshMaterialMap()`（声明在 `BuildingMeshes.h`）。

## PSO 名称
- `opaque` / `opaque_instanced` / `terrain` / `sky` / `shadow_opaque` / `debug`：来自 `PsoLib::Init`
- `islandWater`：B4 通过 `PsoLib::AddPso` 注册（半透明卡通水面，在 `Draw()` 的 `RenderLayer::Water` 绘制）
- A 注册的 `toon`、`outline`、`terrain_toon`、`ghost` 请沿用 `PROMPT.md` 约定名称

## 实例化装饰（B5）
- `IslandDecorations::Generate(*mTerrain, palmMatIndex, rockMatIndex)` 按高度与坡度自动撒点，避开中心半径 18 的建造区
- 结果已上传为 `mDecorationInstanceBuffers[Palm/Rock]`，在 `Draw()` 用 `psoLib["opaque_instanced"]` + `DrawInstancedSubmesh()` 绘制
- 实例数据结构为 `SharedTypes.h` 的 `InstanceData`（World / TexTransform / MaterialIndex / CubeMapIndex）

## 生成脚本（在 `Tools/`）
- `python Tools/gen_island_heightmap.py Textures/terrain/island_513.raw`
- `python Tools/gen_island_blendmap.py Textures/terrain/island_513.raw Textures/terrain/blendmap_island.dds`

## 样例建筑（B6）
- `BuildSampleBuildings()` 当前开启（`ISLAND_SHOW_SAMPLE_BUILDINGS 1`），用 8 个静态 RenderItem 展示全部 6 种建筑；C 接入 `IslandGameState` 后把该宏设为 0 并删除对应调用即可。
- 样例坐标与贴地高度见 `WORKLOG.md` 的 B6 段；中心高原半径约 18、海拔 42，适合作为建造广场。

## 一键启动
项目根目录 `一键启动IslandTycoon.bat`（纯 ASCII 批处理，勿加中文或 `chcp 65001`）：
- 自动查找 MSBuild（含 D 盘 BuildTools）、使用工程自带的 `packages/` 依赖、编译 Debug x64、确保 `bin/dxcompiler.dll` 存在并从仓库根目录启动。
- `/buildonly` 参数只编译不启动。
- 若秒退并提示退出码 5，在安全软件中放行 `bin/IslandTycoon_debug64.exe`。
- 共享库例外改动：`Common/d3dUtil.cpp` 的 `CompileShader` 对 `DXC_OUT_PDB` 做了容错（新版 dxcompiler 无 `-Zi` 时不产 PDB），旧的 `d3d12book_2ed-main` 副本也请同步这一行改动，否则 Debug 下会弹 `HR Failed`。

## 实例化数据注意（务必照做）
- 写入 `InstanceData` 时 `World` / `TexTransform` 必须 `XMStoreFloat4x4(&inst.World, XMMatrixTranspose(...))`（着色器按行向量乘、矩阵上传前需转置，同 `C16_InstancingAndFrustumCulling`）；漏转置会让实例模型的平移落进齐次列，几何被放大到铺满全屏。
- `TexTransform` 不要留全零，至少给 `XMMatrixIdentity()`，否则漫反射贴图恒定采样 (0,0)。
