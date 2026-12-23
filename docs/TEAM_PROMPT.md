# 海岛模拟经营 × 赛璐璐风格｜D3D12 期末项目协作提示

> 面向：本项目 4 名组员，以及各自使用的 AI 编程助手。
> 用法：任何人在让 AI 改代码前，先把本文件完整贴给 AI 或让它读取本文件。
> 清理说明：本文件原在临时目录 `AI协作包_可清理/`，现已收进仓库 `docs/TEAM_PROMPT.md` 长期保留；`工程骨架/` 中未进工程的 `IslandGameState.h`、`Toon.hlsl` 放在 `docs/starter/`。
> 不设时间表，按功能依赖推进。

---

## 0. 给 AI 的硬性规则（先读，必须遵守）

1. **绝不原地修改 `d3d12book_2ed-main/` 中的任何文件**。正式工程必须复制 `Demos/C24_Terrain/` 到 `Demos/` 同级目录（建议 `Demos/IslandTycoon/`），仅修改副本。
2. **新工程必须放在 `Demos/` 下**（与 `C24_Terrain` 同级），因为 `.vcxproj` 通过 `..\..\Common\`、`..\..\External\`、`..\..\Shaders\` 引用公共库，换层级会编译失败。同时把 `.sln` / `.vcxproj` 内的工程名与入口类改掉。
3. **尽量不改 `Common/` 与已有 `Shaders/`**：`Common/ShaderLib.h` 提供 `AddShader(name, ComPtr<IDxcBlob>)`，`Common/PsoLib.h` 提供 `AddPso(name, ComPtr<ID3D12PipelineState>)`，均为 public。自定义着色器与 PSO 在自己的 App 中注册即可，避免四人合并冲突。确需改公共库时先在全组同步。
4. **只改自己负责的文件**（见第 6 节）。共享头文件 `IslandGameState.h`、`BuildableDefs.h` 由成员 C 维护，其余人只读；要改字段先同步全组。
5. **遵守 D3D12 帧同步**：保持 `gNumFrameResources = 3` 的 `FrameResource` + fence 等待；`Update()` 中只写当前 `mCurrFrameResource` 的常量缓冲与线性分配器，不要缓存跨帧 GPU 地址。
6. **每次 AI 输出请说明**：改了哪些文件、依赖哪个接口、是否需要其他人同步。

---

## 1. 项目定义与范围

**一句话**：在一座赛璐璐画风的海岛上自由漫游，采集/积累资源、摆放建筑、完成「建成灯塔」目标的轻量模拟经营可交互场景。

### 必做（MVP，全部四人产出围绕这个）
- 一座可漫游的海岛：起伏地形、环绕海水、渐变天空、昼夜循环（主光方向 + 雾色 + 环境光联动）。
- 6 种可建造建筑：小屋、伐木场、采石场、农田、码头、灯塔；至少 3 种资源（木材、石头、食物）与定时产出。
- 鼠标建造交互：选建筑 → 地面出现半透明预览（贴地、合法性着色）→ 左键确认建造 / 右键拆除 / 防重叠与资源校验。
- 达成条件：建成灯塔 → 显示通关提示，可继续自由建造。
- 赛璐璐画风 + ImGui 中「写实 / 赛璐璐」一键切换。
- ImGui HUD：资源栏、建造菜单、目标进度、昼夜与天气开关、风格开关、FPS。

### 明确不做（避免摊大饼）
多人联机、随机地图、AI 居民寻路、复杂科技树、存读档（有余力再加）、DXR 光追、骨骼动画角色、音频系统。

### 操作约定
沿用 `C24_Terrain` 的 `Camera`（WASD 移动、Shift 加速、鼠标拖拽转视角）；数字键 `1`～`6` 选择建筑，`Tab` 开关建造模式，左键放置，右键拆除，`Esc` 或 ImGui 面板调整全局设置。

---

## 2. 已核对的代码库事实（不用再自己猜）

**环境**：VS2022（PlatformToolset `v143`）、NuGet `Microsoft.Direct3D.D3D12 1.614.1`、DXC 编译 `vs_6_6 / ps_6_6 / cs_6_6`、内置 ImGui（`D3DApp::UpdateImgui`、`imgui_impl_dx12`）。先直接打开 `Demos/C24_Terrain/Terrain.sln` 编译运行一次确认环境。

**起手模板 `Demos/C24_Terrain/` 内含**：`TerrainApp.cpp/.h`（主循环与 `Draw()`）、`Terrain.cpp/.h`、`FrameResource.cpp/.h`、`ShadowMap.cpp/.h`、`ParticleSystem.cpp/.h`、`Terrain.sln/.vcxproj`、`imgui.ini`、`packages.config`。

**公共库 `Common/` 已封装**：`d3dApp`、`Camera`、`MathHelper`、`MeshGen`、`ShaderLib`、`TextureLib`、`MaterialLib`、`PsoLib`、`DescriptorUtil`、`LoadM3d`、`SkinnedData`、`Prepass`、`GameTimer`、`d3dUtil`、`UploadBuffer`。

### 需求 → 可复用资源对照表

| 需求 | 现成位置 | 备注 |
|---|---|---|
| 可高度采样地形 | `Demos/C24_Terrain/Terrain.h` | `float GetHeight(float x, float z)` 用于建筑贴地；`LoadHeightmapRaw16()` 读 16-bit **小端 uint16 行优先** RAW，高度 = `HeightScale * v/65535 + HeightOffset`；`CellsPerPatch = 32`，宽高须为 `32*N+1`（本包已生成 513×513 小岛 RAW） |
| 地形材质分层 | `Terrain::SetMaterialLayers` | `NumLayers` 最多 8，可直接做沙滩/草地/岩石色带 |
| 海水 | `C7_Waves` / `C13_WavesCS`，纹理 `Textures/water1.dds` | 简化版：平面 + 两层法线滚动 + `C10_BlendDemo` 的 Alpha 混合 PSO |
| 建筑与植被模型 | `Common/MeshGen.h` | `CreateBox / CreateCylinder / CreateSphere / CreateGeosphere / CreateGrid / CreateQuad`，返回 `MeshGenData`；用基础体拼出小屋、灯塔、椰树 |
| 实例化植被 | `Demos/C16_InstancingAndFrustumCulling` | `psoLib["opaque_instanced"]` |
| 射线拾取 | `Demos/C17_Picking/PickingApp.cpp` | 屏幕坐标 → 世界射线 → 与地形/建筑求交；`psoLib["highlight"]` 可作选中高亮 |
| 粒子特效 | `Demos/C25_ParticlesCS` / `C24_Terrain` 的 `ParticleSystem` | 炊烟、烟花、雨滴；贴图 `Textures/smoke.dds`、`explosion.dds`、`raindrop.dds` |
| 阴影 | `C24_Terrain/ShadowMap.h` + `Shaders/Common.hlsl` 的 `CalcShadowFactor` | PCF 9 tap；卡通风格下可减少 tap 变硬阴影 |
| 光照/雾/昼夜 | `Shaders/SharedTypes.h` 的 `PerPassCB` | 已有 `gLights[16]`、`gAmbientLight`、`gFogColor`、`gFogStart`、`gFogRange`、`gFogEnabled`、`gShadowsEnabled`，直接改值即可，无需新 CB |
| 自定义参数传递 | `PerObjectCB` 的 `gMiscUint4` / `gMiscFloat4` | 可传描边宽度、色阶过渡宽度等，**不用新增根签名** |
| 自定义着色器/PSO | `d3dUtil::CompileShader`、`ShaderLib::AddShader`、`PsoLib::AddPso`、`d3dUtil::InitDefaultPso` | `InitDefaultPso(backBufferFormat, depthStencilFormat, modelInputLayout, rootSig, vs, ps)` 返回完整 PSO 描述；`modelInputLayout` 定义见 `Common/PsoLib.cpp` 第 28～34 行（POSITION/NORMAL/TEXCOORD/TANGENT，共 44 字节） |
| 天空与渐变 | `Shaders/Sky.hlsl` | 改为高度渐变色，替换写实 cubemap |

**现有纹理可直接使用**：`Textures/grass.dds`、`bricks0_color.dds`、`WoodCrate01.dds`、`stonefloor1_diffuse.dds`、`water1.dds`、`treeArray2.dds`、`smoke.dds`、`explosion.dds`、`Textures/terrain/`、`Textures/cubemaps/`。赛璐璐风格建议降低贴图对比度，主要靠纯色材质 `DiffuseAlbedo` + 色阶出效果。

---

## 3. 新工程建议结构

```
Demos/IslandTycoon/
├── IslandTycoon.sln / .vcxproj / .vcxproj.filters / packages.config / imgui.ini
├── IslandTycoonApp.h / .cpp        // 从 TerrainApp 改名扩展，主流程与 ImGui
├── FrameResource.h / .cpp          // 复制自 C24_Terrain
├── ShadowMap.h / .cpp              // 复制自 C24_Terrain
├── ParticleSystem.h / .cpp         // 复制自 C24_Terrain（可选）
├── Terrain.h / .cpp                // 复制自 C24_Terrain（B 可微调）
├── IslandGameState.h               // 成员 C：纯 C++ 游戏状态（见 工程骨架/）
├── BuildableDefs.h                 // 成员 C：建筑与资源配置表（见 工程骨架/）
├── BuildingMeshes.h / .cpp         // 成员 B：程序化建筑模型与 RenderItem 生成
├── PickingUtil.h / .cpp            // 成员 C：屏幕射线与地形/建筑求交
├── Shaders/
│   └── Toon.hlsl                   // 成员 A：ToonPS + OutlineVS + OutlinePS（见 工程骨架/）
└── Textures/terrain/island_513.raw // 成员 B：本包 工程骨架/ 已生成，直接拷贝
```

`RenderLayer` 在原有 `Opaque / Debug / Sky` 基础上扩展：`Outline`（描边）、`Ghost`（建造预览）、`Water`。`Terrain::Draw` 与粒子仍按 `C24_Terrain::Draw()` 的方式单独调用。

---

## 4. 渲染管线与赛璐璐实现方案（成员 A 主责）

### 每帧 `Draw()` 建议顺序
1. `DrawSceneToShadowMap()`（-Opaque + -Terrain，沿用 C24）
2. 切回后台缓冲并清屏（清屏色随昼夜/天气变化）
3. `psoLib["outline"]` + `CullMode = FRONT` → 画建筑/树木的反向外壳描边（**地形不画外壳**）
4. `psoLib["toon"]`（或风格开关关闭时用 `psoLib["opaque"]`）→ 画 Opaque 建筑与道具
5. `psoLib["terrain_toon"]` / `psoLib["terrain"]` → 画海岛地形（按高度 + 法线 Y 硬切沙滩/草地/岩石色带）
6. `psoLib["ghost"]`（Alpha 混合，合法绿色 / 非法红色）→ 画建造预览
7. 海水（半透明 + 法线滚动 + 两档蓝与白色浪花边）
8. `psoLib["sky"]`（渐变天空）
9. 粒子（炊烟 / 雨 / 烟花）
10. ImGui

### 赛璐璐要点
- **分档光照**：把 `ndotl` 用 `smoothstep` 做 2～3 档硬切（本包 `Toon.hlsl` 已是三档起步版），暗部乘冷色、亮部乘暖色；乘以 `CalcShadowFactor` 保留硬阴影。
- **描边**：反向外壳法，`OutlineVS` 沿世界法线外扩（宽度取自 `PerObjectCB.gMiscFloat4.x`），PSO 设 `CullMode = D3D12_CULL_MODE_FRONT`、深度写入开启、颜色为深蓝黑；建筑、树、灯塔使用，地形与水面不用。
- **避坑**：赛璐璐下**关闭法线贴图**（`gNormalMapsEnabled = 0`）和 **SSAO**（`gSsaoEnabled = 0`），否则破坏干净色块；阴影 PCF 减为 1～4 tap 更硬；不要给地形做外壳描边（会露缝）。
- **一键风格开关**：`gState.toonEnabled` 控制第 3～5 步在 `toon/outline` 与原有 `opaque/terrain` 之间切换，答辩时现场对比。

---

## 5. 本包附带的起步骨架（都在 `工程骨架/`）

| 文件 | 用途 | 维护人 |
|---|---|---|
| `BuildableDefs.h` | 3 种资源、6 种建筑的成本/占地/产出/人口配置表，header-only | C 维护，全员只读 |
| `IslandGameState.h` | 资源、建筑列表、建造/拆除/防重叠/产出 Tick、昼夜、幽灵预览状态，纯 C++ 无 DX 依赖 | C 维护，D 用于 UI，A/B 只读 |
| `Toon.hlsl` | `ToonPS` + `OutlineVS` + `OutlinePS` 起步版，与现有 `VertexOut` / 根签名完全兼容 | A 接手扩展 |
| `gen_island_heightmap.py` | 仅用标准库生成 513×513 16-bit 小岛 RAW，可改参数重生成 | B 使用 |
| `island_513.raw` | 已生成好的小岛高度图（526 KB），配套 `HeightScale=60`、`HeightOffset=-18`、`CellSpacing=0.5` | B 直接复制到 `Textures/terrain/` |

以上文件是**建议初版**，可自由修改；但改动 `BuildableDefs.h` / `IslandGameState.h` 的字段前必须同步全组。

---

## 6. 四人分工（文件级边界 + 验收标准）

### A｜渲染与赛璐璐管线（技术负责人）
- **负责文件**：`Shaders/Toon.hlsl`（及自建 Toon 地形/水面/天空着色器）、App 中 PSO/Shader 注册与 `Draw()` 管线部分。
- **任务**：
  1. 用 `ShaderLib::AddShader` + `PsoLib::AddPso` 注册 `toon`、`outline`、`terrain_toon`、`ghost`，不改公共库。
  2. 完成三档卡通光照、反向外壳描边、硬阴影与阶梯雾。
  3. 把 `Sky.hlsl` 改成随昼夜变化的渐变天空；地形改硬边色带。
  4. 提供「写实 / 赛璐璐」一键切换开关（写入 `gState.toonEnabled`）。
- **验收**：能一键切换两套画风；建筑有明显深色描边与硬边明暗；无渲染破损或帧同步报错。
- **依赖**：B 提供的材质/几何体；D 提供的 ImGui 开关入口（可先用临时按键）。

### B｜海岛场景与资产
- **负责文件**：`Textures/terrain/island_513.raw`、`Terrain.h/.cpp`（仅本工程副本）、`BuildingMeshes.h/.cpp`、材质与贴图加载部分。
- **任务**：
  1. 接入小岛高度图，调好 `HeightScale/HeightOffset/CellSpacing` 与沙滩-草地-岩石材质分层，保证海岸线自然、可建区域 `y > 0.5`。
  2. 用 `MeshGen` 拼出 6 种建筑（`meshKey` 必须与 `BuildableDefs.h` 一致：`hut / lumberCamp / quarry / farm / dock / lighthouse`）+ 椰树、岩石等装饰。
  3. 做环绕海面（平面 + `water1.dds` 法线滚动 + 半透明混合）。
  4. 椰树/岩石用 `opaque_instanced` 批量绘制。
- **验收**：从任意角度看海岛轮廓完整、无穿模；6 种建筑可辨识；`Terrain::GetHeight(x,z)` 与渲染地形一致。
- **依赖**：A 提供的 Toon PSO 命名（`toon`、`outline`、`terrain_toon`）。

### C｜建造交互与经营玩法
- **负责文件**：`IslandGameState.h`、`BuildableDefs.h`、`PickingUtil.h/.cpp`、App 中的 `Update()` / 鼠标键盘回调部分。
- **任务**：
  1. 移植 `C17_Picking` 的射线求交：屏幕点 → 世界射线 → 与地形/建筑求交，得到贴地坐标。
  2. 建造模式：选建筑类型 → 更新 `ghostX/Y/Z` 与 `ghostValid` → 合法绿色/非法红色预览；左键 `PlaceBuilding`，右键 `RemoveBuildingAt`；`R` 键旋转朝向。
  3. 昼夜推进 `Tick(dt)` 与资源定时产出，建成灯塔置 `gameWon`。
  4. 把建筑实例同步成 RenderItem 写入当前帧 ObjectCB（含描边宽度 `gMiscFloat4.x`）。
- **验收**：资源不足、重叠、在海里放置都会被拒；建筑准确贴地；产出与昼夜数值正常增长；通关可触发。
- **依赖**：B 的地形高度与建筑几何体；A 的 PSO 名称。

### D｜UI、整合与展示
- **负责文件**：App 中 `UpdateImgui()`、主程序整合/配置与文档部分（如 `README.md`、`演示说明.md`）。
- **任务**：
  1. ImGui 资源栏（木/石/食、人口）、6 个建造按钮（显示成本与快捷键、买不起置灰）、目标进度条、通关弹窗。
  2. 全局设置面板：昼夜速度/时刻、下雨开关、写实↔赛璐璐切换、FPS 与已启用 D3D12 技术列表。
  3. 负责四份代码的合并联调、解决编译错误、整理演示流程与截图/录屏材料。
  4. 有余力时接入 GPU 粒子做建筑炊烟与通关烟花。
- **验收**：不看代码也能在 1 分钟内玩明白；一键展示风格切换与建造流程；工程可干净编译运行。
- **依赖**：C 的 `GameState` 结构体与 B/A 的最终资源。

### 协作接口约定（先定后写）
1. 第一次合并前，四人共同确认 `BuildableDefs.h` 的 6 个 `meshKey`、资源类型与成本表。
2. PSO 名称统一：`toon`、`outline`、`terrain_toon`、`ghost`、`opaque`、`sky`、`shadow_opaque`。
3. 建筑 RenderItem 由 C 生成、B 提供几何体、A 提供 PSO，任何一方不改其他人的文件。

---

## 7. 联调检查清单

- [ ] 复制 `C24_Terrain` 后相对路径仍正确，空工程可编译运行。
- [ ] `island_513.raw` 路径正确，`Terrain::GetHeight()` 返回值与肉眼地形一致。
- [ ] 三个 `FrameResource` fence 正常，连续运行无 D3D12 调试层报错。
- [ ] 描边只在建筑/树上，地形与水面无外壳破面。
- [ ] 建造预览贴地、变色、防重叠、扣资源；右键拆除正常。
- [ ] 昼夜变化带动主光、阴影与雾色，ImGui 风格开关即时生效。
- [ ] 建成灯塔弹出通关提示，仍可继续漫游建造。
- [ ] ImGui HUD 显示资源、人口、目标、FPS 与所用 D3D12 技术点。

---

## 8. 答辩演示要点

1. 先展示「写实 → 赛璐璐」一键切换（说明自定义 HLSL、PSO、描边 Pass）。
2. 演示完整循环：选建筑 → 预览 → 放置 → 等待产出 → 建灯塔通关。
3. 说明用到的 D3D12 技术：三帧资源与 fence 同步、ShadowMap、地形曲面细分、程序化几何与实例化、GPU 计算着色器粒子、Bindless 描述符堆、ImGui 集成、昼夜光照与雾。
