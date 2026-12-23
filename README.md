# IslandTycoon · 赛璐璐海岛模拟经营（D3D12 期末项目）

DirectX 12 课程期末小组作业。基于 Frank Luna《DirectX 12 3D 游戏开发导论（第二版）》配套代码的 `C24_Terrain` 扩展：
在一座赛璐璐画风的海岛上自由漫游、采集资源、摆放建筑，目标「建成灯塔」。

## 快速开始

- 环境：Windows 10/11、VS2022 C++ 工具链（MSBuild）、Windows SDK（含 DXC）。依赖包 `Microsoft.Direct3D.D3D12 1.614.1` 已随仓库放在工程 `packages/` 里，**不需要联网还原 NuGet**。
- 双击仓库根目录的 **`一键启动IslandTycoon.bat`**：自动定位 MSBuild → 编译 Debug x64 → 部署 `dxcompiler.dll` → 启动游戏。
  - 加参数 `一键启动IslandTycoon.bat /buildonly` 只编译不启动。
- 操作：`WASD` 移动、`Shift` 加速、鼠标拖拽转视角、`Esc` 退出。
- 若双击后窗口一闪而退并提示退出码 5：把 `d3d12book_2ed-main\bin\IslandTycoon_debug64.exe` 加入安全软件白名单（火绒 / Windows 安全中心）。

## 当前进度（截至 2026-12-23）

| 部分 | 负责人 | 状态 | 说明 |
|---|---|---|---|
| **B** 海岛场景与资产 | 已完成 | ✅ | 独立工程 `Demos/IslandTycoon`、513×513 小岛高度图 + 3 层混合贴图、6 种建筑程序化模型（`BuildingMeshes`）、卡通海面、椰树/岩石实例化（`IslandDecorations`）、8 栋样例建筑摆放、一键启动脚本 |
| **A** 渲染与赛璐璐管线 | 待认领 | ⬜ 待开始 | 起步着色器见 `docs/starter/Toon.hlsl`；PSO 命名约定 `toon / outline / terrain_toon / ghost` |
| **C** 建造交互与经营玩法 | 待认领 | ⬜ 待开始 | 起步头文件见 `docs/starter/IslandGameState.h`、工程内 `BuildableDefs.h` |
| **D** UI、整合与展示 | 待认领 | ⬜ 待开始 | 接手 `IslandTycoonApp::UpdateImgui()` 与主流程整合 |

场景目前包含：海岛地形（沙滩/草地/岩石）、卡通海面、天空球、90 棵椰树 + 60 块岩石、8 栋样例建筑（灯塔 / 小屋×2 / 伐木场 / 采石场 / 农田×2 / 码头，覆盖全部 6 种建筑类型）。
样例摆放由 `Demos/IslandTycoon/IslandTycoonApp.cpp` 的宏 `ISLAND_SHOW_SAMPLE_BUILDINGS`（默认 `1`）控制，C 接入正式建造系统后改为 `0` 即可关闭。

## 四人分工（文件级边界）

| 成员 | 负责 | 主要文件 | 验收标准 |
|---|---|---|---|
| **A** 渲染与赛璐璐管线（技术负责人） | 注册 `toon / outline / terrain_toon / ghost` PSO、三档卡通光照、反向外壳描边、硬阴影、渐变天空、写实↔赛璐璐一键开关 | `Shaders/Toon.hlsl`、App 中 PSO/Shader 注册与 `Draw()` 管线 | 一键切换两套画风；建筑有深色描边与硬边明暗；无渲染破损 |
| **B** 海岛场景与资产 | 地形高度图与 3 层混合贴图、6 种建筑几何体、海水、椰树/岩石实例化、材质 | `Terrain.h/.cpp`（工程内副本）、`BuildingMeshes.h/.cpp`、`IslandDecorations.h/.cpp`、`Textures/terrain/`、`Tools/`、`Shaders/IslandWater.hlsl` | 海岛轮廓完整无穿模；6 种建筑可辨识；`Terrain::GetHeight` 与渲染一致（已完成） |
| **C** 建造交互与经营玩法 | 射线拾取、贴地幽灵预览、建造/拆除/防重叠/资源校验、定时产出、昼夜推进、灯塔通关、实例化建筑 RenderItem | `IslandGameState.h`、`BuildableDefs.h`、`PickingUtil.h/.cpp`、App 的 `Update()` 与鼠标键盘回调 | 非法放置被拒；建筑准确贴地；产出与昼夜正常；通关可触发 |
| **D** UI、整合与展示 | 资源栏、建造菜单、目标进度、通关弹窗、设置面板、四份代码合并联调、演示/文档 | App 的 `UpdateImgui()`、`README.md`、演示文档 | 1 分钟内能上手；可现场演示风格切换与完整循环；工程干净编译 |

> 完整分工与任务清单见 [`docs/TEAM_PROMPT.md`](docs/TEAM_PROMPT.md) 第 6 节。

## 注意事项（写代码 / 让 AI 改代码前必读）

1. **新工程只改 `d3d12book_2ed-main/Demos/IslandTycoon/`**；不要改 `Demos/C24_Terrain` 等原始 Demo。
2. 新工程必须留在 `Demos/` 下（与 `C24_Terrain` 同级），`.vcxproj` 用 `..\..\Common\`、`..\..\External\`、`..\..\Shaders\` 相对路径引用公共库，换层级会编译失败。
3. 扩展渲染用 `ShaderLib::AddShader` / `PsoLib::AddPso`（均为 public），**尽量不改 `Common/`**。唯一例外：`Common/d3dUtil.cpp` 的 DXC PDB 容错（保留）。
4. 往工程加 `.cpp/.h` 时，同步更新 `IslandTycoon.vcxproj`（和 `.filters`）；工程已带 `/utf-8`，源码可写中文注释。
5. **写 `InstanceData` 时 `World` 和 `TexTransform` 必须 `XMStoreFloat4x4(..., XMMatrixTranspose(...))`**，`TexTransform` 不要留全零（会铺满全屏/采样固定点，曾踩过坑）。
6. 保持三帧 `FrameResource` + fence 同步，`Update()` 只写当前 `mCurrFrameResource`。
7. 共享头文件 `BuildableDefs.h`、`IslandGameState.h` 由 C 维护，其他人只读；改字段先全组同步。`meshKey` 统一为 `hut / lumberCamp / quarry / farm / dock / lighthouse`。
8. `一键启动IslandTycoon.bat` 必须保持**纯 ASCII 且不要加 `chcp 65001`**（cmd 按 GBK 解析 UTF-8 会错位）。
9. 提交前确认 `.gitignore` 生效：`bin/`、`x64/`、`.vs/`、`HLSL PDB/`、`Tools/nuget.exe` 不应进仓库。
10. 改动后在 `d3d12book_2ed-main/Demos/IslandTycoon/WORKLOG.md` 末尾追加记录（时间 / 内容 / 给其他人的约定），合并时直接追加，方便所有人看进度。

## 文档索引

| 文档 | 内容 |
|---|---|
| [`docs/TEAM_PROMPT.md`](docs/TEAM_PROMPT.md) | 完整项目定义、需求→代码资源对照、渲染方案、四人分工与验收标准、联调检查清单、答辩要点（给组员和各自 AI 的必读文件） |
| [`d3d12book_2ed-main/Demos/IslandTycoon/WORKLOG.md`](d3d12book_2ed-main/Demos/IslandTycoon/WORKLOG.md) | 工作日志与进度（追加式） |
| [`d3d12book_2ed-main/Demos/IslandTycoon/B_ASSETS.md`](d3d12book_2ed-main/Demos/IslandTycoon/B_ASSETS.md) | B 部分资产对接表：submeshKey / 建筑枚举 / 材质名 / 地形参数 / PSO 命名 |
| [`docs/starter/IslandGameState.h`](docs/starter/IslandGameState.h) | 给 C 的起步版游戏状态头文件（纯 C++，无 DX 依赖） |
| [`docs/starter/Toon.hlsl`](docs/starter/Toon.hlsl) | 给 A 的起步版 ToonPS + OutlineVS/PS（与现有根签名兼容） |

## 目录结构

```
.
├── 一键启动IslandTycoon.bat         # 编译 + 启动（/buildonly 只编译）
├── docs/                            # 分工、注意事项、起步骨架
│   ├── TEAM_PROMPT.md
│   └── starter/{IslandGameState.h, Toon.hlsl}
└── d3d12book_2ed-main/              # 书配套代码（Common / Shaders / Textures / External …）
    ├── bin/                         # 编译产物（git 忽略）
    └── Demos/IslandTycoon/          # 本项目工程（唯一需要改的目录）
        ├── IslandTycoonApp.h/.cpp   # 主流程、渲染、ImGui
        ├── BuildingMeshes.h/.cpp    # 6 种建筑 + 椰树/岩石/水面几何
        ├── IslandDecorations.h/.cpp # 实例化植被与岩石撒点
        ├── Terrain / ShadowMap / FrameResource / ParticleSystem（复制自 C24_Terrain）
        ├── BuildableDefs.h          # 建筑与资源配置表（C 维护）
        ├── Shaders/IslandWater.hlsl # 卡通海面
        ├── Textures/terrain/        # island_513.raw、blendmap_island.dds
        ├── Tools/                   # 高度图 / 混合贴图生成脚本
        ├── B_ASSETS.md、WORKLOG.md
        └── packages/                # D3D12 NuGet 依赖（随仓库提交，离线可编译）
```
