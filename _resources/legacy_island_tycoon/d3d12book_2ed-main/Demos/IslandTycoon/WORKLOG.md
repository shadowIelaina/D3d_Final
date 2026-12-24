# IslandTycoon 工作日志（全员可见）

> 本文件记录每次实际完成的工作，按时间追加，不覆盖旧记录。
> 负责人标记：A=赛璐璐渲染 / B=海岛场景与资产 / C=建造与经营 / D=UI 与整合。
> 当前主要记录 B 部分进度；其他人合并代码时请在末尾追加自己的条目。

## B 部分分步计划

1. **B1 独立工程初始化**：复制 `C24_Terrain` 为 `Demos/IslandTycoon`，改工程名、设置调试工作目录，保证 F5 能找到 `Textures/`、`Models/`、`Shaders/`。
2. **B2 海岛地形**：接入 513×513 小岛 RAW + 自制三层混合贴图（沙滩→草地→岩石），调高度与相机，验证 `Terrain::GetHeight()` 与海岸线。
3. **B3 程序化资产**：用 `MeshGen` 拼出 6 种建筑 + 椰树/岩石 + 水面几何，统一 `meshKey` 与材质表，交给 C 直接生成 RenderItem。
4. **B4 海水与岛屿材质**：海面滚动法线着色器、岛屿配色与材质注册、给 A 的 PSO 命名钩子。
5. **B5 实例化装饰撒点**：按高度图/坡度自动撒椰树与岩石，输出 `InstanceData` 列表与 `B_ASSETS.md` 对接文档。

---

## 2026-12-23 · B1 独立工程初始化（已完成）

- 从 `Demos/C24_Terrain` 复制出独立工程 `Demos/IslandTycoon/`（未改动原模板）。
- 重命名 `Terrain.sln / .vcxproj / .vcxproj.filters` → `IslandTycoon.*`，`TerrainApp.h/.cpp` → `IslandTycoonApp.h/.cpp`，类 `TerrainApp` → `IslandTycoonApp`，`<RootNamespace>` 同步更新。
- 在 Debug|x64 与 Release|x64 中增加 `<LocalDebuggerWorkingDirectory>$(SolutionDir)..\..\</LocalDebuggerWorkingDirectory>`，使 F5 从仓库根目录启动，`Textures/`、`Models/`、`Shaders/`、`Shaders/` 相对路径均有效。
- 删除复制来的 `imgui.ini`，运行时自动生成。
- 待办：B2 接入海岛高度图与三层混合贴图。

## 2026-12-23 · B2 海岛地形（已完成）

- 新增 `Tools/gen_island_heightmap.py` 与 `Tools/gen_island_blendmap.py`（仅 Python 标准库），生成：
  - `Textures/terrain/island_513.raw`：513×513、16-bit 小端 RAW，`HeightScale=60`、`HeightOffset=-18`、`CellSpacing=0.5`，海平面 y=0，中心最高约 42，可建陆地约 46%。
  - `Textures/terrain/blendmap_island.dds`：513×513 RGBA8 DDS（DX10 头），G 通道=草地权重、B 通道=岩石权重，按高度与坡度从 RAW 计算出沙滩→草地→岩石的过渡。
- `IslandTycoonApp.cpp`：
  - 地形 `InitInfo` 切换为小岛 RAW，`NumLayers = 3`；`SetMaterialLayers` 设为沙滩(`terrainlayer1`) / 草地(`terrainlayer0`) / 岩石(`terrainlayer2`)，blendMap0 用 `blendMapIsland`。
  - `LoadTextures()` 用 `CreateDDSTextureFromFileEx` + `TextureLib::AddTexture` 注册 `blendMapIsland`（`BuildCbvSrvUavDescriptorHeap()` 会自动分配 BindlessIndex，未改 `Common/`）。
  - 删除原 C24 石柱展示场景的 RenderItem，只保留天空球；初始相机改为俯视海岛 `(0,78,-145) → (0,8,0)`；阴影图降为 2048；环境光调亮。
- `IslandTycoonApp.h`：默认关闭法线贴图与反射（配合赛璐璐），细分参数调整为 `MaxTess=4 / 40..600`。
- 给 C 的接口：`Terrain::GetHeight(x,z)` 可直接用于建筑贴地；可建造判定建议 `y > 0.5f`。
- 待办：B3 程序化建筑与装饰资产。

## 2026-12-23 · B3 程序化建筑与装饰资产（已完成）

- 新增 `BuildingMeshes.h/.cpp`：`BuildIslandAssetGeometry()` 用 `MeshGen` 基础体组合并上传单个 `MeshGeometry`（`islandAssetGeo`，R32 索引），底面全部锚定 `y=0`：
  - 建筑 6 种：`hut`、`lumberCamp`、`quarry`、`farm`、`dock`、`lighthouse`（与 `BuildableDefs.h` 的 `meshKey` 一致）
  - 装饰：`palm`、`rock`；海面：`waterSurface`（600×600 网格）
  - 提供 `GetSubmeshMaterialMap()` / `MaterialForSubmesh()` 供 C 创建 RenderItem 时查材质名。
- `LoadGeometry()` 移除原书石柱/头骨模型加载，改为 `shapeGeo`（天空）+ `islandAssetGeo`。
- 更新 `.vcxproj` 与 `.vcxproj.filters`，加入新增源文件。
- 给 C 的接口：按 `submeshKey` 取 `mGeometries["islandAssetGeo"]->DrawArgs[key]`，世界矩阵平移到 `mTerrain->GetHeight(x,z)`。

## 2026-12-23 · B4 海水与岛屿材质（已完成）

- 新增 `Shaders/IslandWater.hlsl`：双层滚动采样 `water1.dds`，卡通两档蓝＋白色浪花＋菲涅尔边缘，alpha 来自材质；编译入口 `-E VS -T vs_6_6` 与 `-E PS -T ps_6_6`，复用现有根签名。
- `IslandTycoonApp::BuildPSOs()` 用 `ShaderLib`/`PsoLib::AddPso` 模式注册 `islandWater`（SrcAlpha/InvSrcAlpha 混合，关闭深度写入），未改 `Common/`。
- `IslandTycoonApp::BuildMaterials()` 在 `MaterialLib::Init` 之后追加 7 个纯色低对比材质：`islandHut`、`islandWood`、`islandStone`、`islandFarm`、`islandLighthouse`、`islandPalm`、`islandWater`。
- `RenderLayer` 新增 `Water`；`BuildRenderItems()` 添加海面 RenderItem；`Draw()` 在地形之后绘制海面。
- `mRainEmitRate` 默认改为 0（晴天开局，D 可通过 ImGui 滑条开雨）。

## 2026-12-23 · B5 实例化装饰撒点与对接（已完成）

- 新增 `IslandDecorations.h/.cpp`：`Generate()` 按高度 `[2,34]`、坡度 `<0.7`、中心半径 `>18` 自动撒最多 90 棵椰树 + 60 块岩石，返回 `InstanceData` 列表。
- `IslandTycoonApp::BuildDecorationInstances()` 在 `BuildMaterials()` 之后创建两个实例缓冲；`Draw()` 用 `psoLib["opaque_instanced"]` + `DrawInstancedSubmesh()` 绘制。
- 复制共享 `BuildableDefs.h` 到工程（由 C 维护）。
- 新增 `B_ASSETS.md`：给 A/C/D 的地形参数、submeshKey、材质名、PSO 名与一键启动说明。

## 2026-12-23 · 一键启动入口（已完成并实机编译通过）

- 在项目根目录新增 `一键启动IslandTycoon.bat`：找 MSBuild、按需还原 NuGet `Microsoft.Direct3D.D3D12 1.614.1`、编译 Debug x64、部署 `dxcompiler.dll`、从仓库根目录启动 exe。支持 `/buildonly` 参数只编译不启动。
- 修复导致「无法启动」的 4 个实际问题：
  1. 原 bat 保存为 UTF-8 中文并带 `chcp 65001`，cmd.exe 解析时按 GBK 读字节流导致整行错位、把中文拆成命令执行 → 重写为**纯 ASCII 英文提示**，不调用 `chcp`。
  2. 本机 VS 装在 `D:\Program Files\Microsoft Visual Studio\2022\BuildTools`，原脚本只查 C 盘 → 新增 vswhere + 跨盘扫描 `C/D/E/F` 的 VS / BuildTools。
  3. BuildTools 无内置 NuGet.exe 且首次还原失败 → 把 `Microsoft.Direct3D.D3D12.1.614.1` 解压到工程 `packages/`，随工程携带，启动脚本无需联网；`Tools/nuget.exe` 作为备用还原工具。
  4. MSVC 默认按 GBK 解析 UTF-8 中文注释，出现注释吞行导致 C++ 语法错误 → `.vcxproj` 的 x64 配置加 `/utf-8`；同时修复 `BuildingMeshes.cpp` 中 `MeshGenData` 误用 `DrawArgs` 的问题。
- 运行时资源路径改为相对工程自包含：`Demos/IslandTycoon/Textures/terrain/...`；`dxcompiler.dll` 从 Windows SDK 拷入 `bin/`。
- 验证结果：`IslandTycoon_debug64.exe` 已成功编译生成（Debug x64，约 6.7 MB），仅剩 `Common/d3dApp.h` 的 C4828 编码警告（原书文件，不影响运行）。
- 环境限制说明：本会话的安全软件拦截新编译 exe 的进程创建（退出码 5，未进入 WinMain），因此在 AI 会话内无法看到运行画面；用户本机双击时若同样秒退并提示退出码 5，需在安全软件中放行 `IslandTycoon_debug64.exe`。

## 2026-12-23 · B6 样例建筑摆放（已完成）

- `IslandTycoonApp.h/.cpp` 新增 `BuildSampleBuildings()`，在 `BuildRenderItems()` 末尾调用；用宏 `ISLAND_SHOW_SAMPLE_BUILDINGS`（默认 1）控制，C 接入正式建造系统后改为 0 即可关闭。
- 摆放 8 个样例 RenderItem 到 `RenderLayer::Opaque`（自动接收/投射阴影），全部通过 `mTerrain->GetHeight(x,z)` 贴地：
  - 中心高原（海拔 42）：灯塔 (0,0)、小屋 (-9,-7)/(10,8)、伐木场 (-10,9)、采石场 (9,-10)、农田 (-2,14)/(15,1)
  - 北侧浅滩：码头 (0,-100)，高度约 2.18，贴地偏移 -0.4
- 材质通过 `IslandAssets::MaterialForSubmesh()` 查表，网格取自 `mGeometries["islandAssetGeo"]->DrawArgs`。

## 2026-12-23 · 修复 DXC PDB 兼容性崩溃（`Common/d3dUtil.cpp`，共享库例外改动）

- 现象：Debug 构建双击启动后弹出 `HR Failed`，提示 `result->GetOutput(DXC_OUT_PDB, ...) failed in Common\d3dUtil.cpp: line 107; error: 参数错误`。
- 原因：`d3dUtil::CompileShader` 在 `_DEBUG` 下无条件调用 `GetOutput(DXC_OUT_PDB)` 并 `ThrowIfFailed`；而新版 `dxcompiler.dll`（Windows SDK 10.0.22621 / 10.0.26100，本机从 SDK 拷入 `bin/`）在编译参数不带 `-Zi` 时不会产出 PDB，该调用返回 `E_INVALIDARG`。
- 修复：改为容错写法——仅当 `GetOutput(DXC_OUT_PDB)` 成功且返回非空时才写 `HLSL PDB/`，否则跳过；不影响 DXIL 产物与运行。这是唯一一处允许修改 `Common/` 的改动（向后兼容旧版 DXC，对所有 Demo 无害）。
- 修复后已重新编译通过（`bin/IslandTycoon_debug64.exe`）。

## 2026-12-23 · 修复实例化装饰矩阵与空错误弹窗（用户实机截图反馈）

- 现象：游戏窗口满屏纯绿色，中间露出一条灰白细缝；同时每隔约 0.5 秒弹出标题为「错误」的空对话框。
- 原因 1（满屏绿）：`IslandDecorations::Generate()` 写 `InstanceData.World` 时直接存 `XMStoreFloat4x4(&inst.World, S*R*T)`，**漏了 `XMMatrixTranspose`**（着色器按行向量 `mul(v, world)` 取矩阵，上传前必须转置，同 C16 的写法）。矩阵转置后平移落入齐次列，导致 90 棵椰树（`islandPalm` 绿色）被放大成覆盖全屏的巨型面片，岩石为灰白那条细缝。此外 `TexTransform` 为全零矩阵，一并改为单位阵。
- 原因 2（空弹窗）：原书 `IslandTycoonApp::ReadParticleCounts()` 内 `if(mDisplayedRainParticleCount == 0) MessageBox(0,0,0,0);` 的调试弹窗。B 部分把默认雨量 `mRainEmitRate` 设为 0（海岛默认不下雨），粒子数恒为 0，于是每 0.5s 弹一次空框。已删除该行，ImGui 里调高 Rain emit rate 仍可下雨。
- **给其他人的约定**：任何自己写 `InstanceData` 的地方（C 若用实例化批量画建筑/树），`World` 与 `TexTransform` 都必须 `XMStoreFloat4x4(..., XMMatrixTranspose(...))`。
- 修复后重新编译通过（`bin/IslandTycoon_debug64.exe`）。

## 2026-12-24 · 修复 Debug 构建启动即弹 `HR Failed`（缺 D3D12 调试层，`Common/d3dApp.cpp`，共享库例外改动）

- 现象：双击启动立即弹出 `HR Failed`：`D3D12GetDebugInterface(IID_PPV_ARGS(&debugController0)) failed in Common\d3dApp.cpp; line 430; error: 应用程序要求的操作依赖于已缺失或不匹配的 SDK 组件。`
- 原因：Debug 构建在 `D3DApp::InitDirect3D()` 里无条件启用 D3D12 调试层；调试层属于 Windows 可选组件「图形工具 / Graphics Tools」，本机 `C:\Windows\System32\d3d12SDKLayers.dll` 不存在，`D3D12GetDebugInterface` 返回 `DXGI_ERROR_SDK_COMPONENT_MISSING`（同一原因下 `DXGI_CREATE_FACTORY_DEBUG` 创建工厂也会失败）。
- 修复：把调试层改为容错——`D3D12GetDebugInterface` 成功才 `EnableDebugLayer()` 并设置 `DXGI_CREATE_FACTORY_DEBUG`，失败则跳过、正常以非调试层运行；不影响渲染与帧同步逻辑。这是继 `d3dUtil.cpp` DXC PDB 容错之后第二处允许改 `Common/` 的地方，对所有 Demo 无害。
- 若需要调试层校验（可选，需管理员权限）：`DISM /Online /Add-Capability /CapabilityName:Tools.Graphics.DirectX~~~~0.0.1.0`，或「设置 → 应用 → 可选功能 → 添加 → 图形工具」。
- 修复后已重新编译并实机启动验证通过（窗口正常显示、FPS 正常）。

## 2026-12-24 · 仓库瘦身：未使用素材移至桌面 `d3d素材`（保留可运行最小集）

- 目的：只保留 IslandTycoon 编译与运行必需的文件，其余「素材」移出仓库（移动而非删除，随时可拷回）。
- 已移走（共约 495 MB / 375 项）：`Demos/` 下除 `IslandTycoon` 外的全部 35 个原书 Demo、整个 `Models/`（工程已不用 m3d/skull，LoadGeometry 用 MeshGen）、`Textures/` 中未被 `TextureLib::Init` 引用的 78 个贴图/原始图（多张 25MB 立方体图、head/jacket/pants 角色贴图、terrain 的 jpg/png/bmp 与 heightmap2049/4097 等）、`Shaders/` 中未被 `ShaderLib::Init` 编译的 10 个 hlsl（Basic*/BezierTessellation/Blur/TreeSprite/VecAdd/WaveSim）。
- 保留的硬依赖：`Common/`、`External/`、`Demos/IslandTycoon/`（含 packages）、`Shaders/` 的 21 个被编译/被 include 的 hlsl、`Textures/` 的 53 个 TextureLib 强制加载贴图 + `smoke.dds`（文档中列为可用素材，故特意保留）、`bin/`。
- **给其他人的约定**：① `TextureLib::Init` 对清单内每个贴图都 `ThrowIfFailed`，缺文件必崩，不要随意删 `Textures/`；② 想用被移走的素材（如 `Models/*.m3d`、额外立方体图、`smoke.dds` 之外的贴图）就从桌面 `d3d素材` 按原相对路径拷回；③ 新增贴图/着色器仍走 `TextureLib::AddTexture` / `ShaderLib::AddShader`，不要改 `Common/`。
- 验证：移动后重新编译通过，`bin\IslandTycoon_debug64.exe` 实机启动正常（FPS ~2000）。

## 2026-12-24 · A 部分：赛璐璐渲染与管线（已完成并实机验证）

- **新增着色器（全部在工程内，未改 `Common/` 与共享 `Shaders/`）**
  - `Demos/IslandTycoon/Shaders/Toon.hlsl`：`ToonPS`（三档硬边明暗 + 硬高光 + 阶梯雾，支持 `DRAW_INSTANCED` 实例化变体）、`OutlineVS`（反向外壳沿法线外扩）+ `OutlinePS`、`GhostPS`（建造幽灵预览）。
  - `Demos/IslandTycoon/Shaders/ToonUtils.hlsl`：共用函数 `ToonHardShadowFactor`（单 tap 硬阴影，替代 PCF 9 tap）、`ToonLightBand`（三档明暗权重）、`ToonStepFog`（三级阶梯雾）。
  - `Demos/IslandTycoon/Shaders/TerrainToon.hlsl`：`#include "Shaders/Terrain.hlsl"` 复用 VS/HS/DS 与材质混合函数，只替换 PS 做地形硬边色带（地形不做外壳描边，避免露缝）。
  - `Demos/IslandTycoon/Shaders/SkyGradient.hlsl`：渐变天空，地平线取 `gFogColor`、天顶冷蓝 + 太阳方向光晕，后续昼夜只改 `gFogColor`/`gLights[0].Direction` 即联动。
  - 新增 4 个 hlsl 已同步 `IslandTycoon.vcxproj` / `.filters`（`CopyFileToFolders` 到 `bin\Shaders`）。
- **PSO 注册（`IslandTycoonApp::BuildPSOs`，统一 `ShaderLib::AddShader` + `PsoLib::AddPso`）**
  - `toon`（standardVS + ToonPS）、`toon_instanced`（instancedStandardVS + ToonPS 实例化变体）
  - `outline` / `outline_instanced`（CullMode = FRONT 的反向外壳）
  - `terrain_toon`（terrainVS/HS/DS + TerrainToon ToonPS，PATCH 拓扑）
  - `ghost`（半透明、不写深度、双面）、`sky_toon`（渐变天空）
- **`Draw()` 双管线**：toon 顺序 = 描边(建筑+植被) → Toon 光照 → 地形色带 → 卡通海面 → 建造幽灵 → 渐变天空；写实模式仍走原 `opaque / opaque_instanced / terrain / sky`。`RenderLayer` 新增 `Ghost`（`Outline` 未单列，描边直接用 Opaque 层列表重画）。
- **一键切换**：`mToonEnabled`（默认开）；`T` 键切换 + ImGui「Rendering (Toon)」面板勾选与两个滑条（Outline Width 默认 0.22、Toon Band Sharpness 默认 0.03）。`mMainPassCB` 打开阶梯雾（`gFogEnabled=1`，start 140 / range 520，浅蓝雾色）。
- **给 C 的接口（建造预览）**：往 `RenderLayer::Ghost` 加 RenderItem 即可用 `ghost` PSO；`PerObjectCB.gMiscUint4.x`：0=材质色 / 1=合法绿 / 2=非法红；`gMiscFloat4.w`>0 时作半透明度，0 则用材质 alpha。
- **给 D 的接口**：把 ImGui 勾选绑到 `gState.toonEnabled` 时直接复用 `mToonEnabled`；描边/过渡宽度用 `mOutlineWidth`、`mToonBandSharpness`；昼夜循环改 `mMainPassCB.gFogColor` 与主光方向即可让天空/雾/明暗同步。
- **约定/坑**：① 实例化路径（椰树/岩石）不绑定 PerObjectCB，`ToonPS`/`OutlineVS` 在 `DRAW_INSTANCED` 下用固定过渡宽度 0.03 与描边 0.10；② 任何新的"物体级"可调参数走 `PerObjectCB.gMiscFloat4/gMiscUint4`，不要加根签名；③ 地形仍用 world 矩阵在 `PerTerrainCB`，不要往地形上套 `gMiscFloat4`。
- **验证**：Debug x64 编译通过（仅原有 C4828 编码警告）；实机启动后截图确认：建筑/椰树有深色描边、明暗为硬边色块、天空渐变、ImGui 出现 Rendering (Toon) 面板；`T` 键可在写实/赛璐璐间切换。

## 2026-12-24 · 场景规划与俯视图（模型升级前置）

- 新增工具 `Tools/gen_island_topview.ps1`（纯 PowerShell + GDI+，无 Python 依赖）：读取 `island_513.raw` 生成 1024×1024 俯视规划图，含高度/坡度着色（海面渐变、沙滩、草地、陡坡岩石）、32 世界单位网格、五大功能区圆圈与建筑点位菱形标注。
- 产出：仓库根 `island_layout_topview.png`（1 格 = 32 世界单位，屏幕上方 = 北 = -z，岛屿范围 [-128,128]）。
- 场景规划（拟按此重排样例摆放，等确认后落地）：
  - `灯塔中央广场` (0,0) r22：灯塔 + 石砌广场；
  - 村庄 4 小屋：(-9,-7) (10,8) (16,-4) (-15,-3)，石径串联；
  - `林地·伐木区` (-42,38) r34：伐木场 + 原木堆/树桩装饰；
  - `岩壁·采石区` (48,-40) r30：采石场 + 碎石堆/矿车；
  - `农田区` (8,58) r32：农田 ×2 (-8,55)、(20,50)；
  - `沙滩·码头区` (0,-104) r30：码头 (0,-100) + 栈桥/小船/防波堤礁石。
- 模型升级清单（下一步重做 `BuildingMeshes.cpp`，`meshKey` 接口保持不变，C 无需改）：6 种建筑改为 6~14 个 submesh 部件的"低模高辨识"剪影（例：灯塔=石基座+锥形塔身+环廊+灯室+穹顶），新增松树/灌木/岩石变体/木桶/板条箱/旗帜/灯笼柱/篝火等道具；装饰撒点扩展为椰树/松树/灌木/岩石四类分区实例化。
- 风格定位：沿用已完成的 Toon 管线（描边+硬阴影+色块+渐变天空），几何走"原神/BOTW 式剪影化低模"；仓库无外部美术资源，不做原画级贴图精度。
