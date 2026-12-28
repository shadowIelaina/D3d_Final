# M8+ 并行工作路线与 GitHub 协作协议（WORKSTREAMS）

> 面向 **我（主线 / 集成 owner）、组员 A、组员 B** 三人并行推进 **M8 ~ M13 玩法阶段**。
> 本文只做**规划与协作约定**，不改任何渲染/玩法代码；技术方案底稿见 [PLAN.md](PLAN.md) §9，协作与编码规范见 [COLLABORATION.md](COLLABORATION.md)，性能预算见 [PERFORMANCE.md](PERFORMANCE.md)。
> 状态基线：渲染 / 性能线 M0 ~ M7 已收尾（M6 环境调参已取消并回退，场景固定）；**玩法 M8 ~ M13 未开工**。

---

## 0. 一页速览

### 0.1 三条路线

| 路线 | 主题 | 建议负责人 | 对应里程碑 | 核心交付 | 首个可运行产物 |
|---|---|---|---|---|---|
| **A** | **操控与相机内核**（角色 / 跟拍相机 / 船 / 上下船 + 主干接线与集成） | **我**（主线） | M8、M9；M10/M11 的引擎侧接线 | 可操控角色、风之杖式 Follow 相机、可驾驶小船、航迹泡沫、`GameSession` 状态机、多岛切换接线 | CP1：Follow 相机 + 行走演示 |
| **B** | **世界与关卡内容**（数据底座 / 海图数据 / 主角与船拆分 / 风格包 / 首岛路线与交互 / 多岛） | **组员 A** | M10、M11；M13 的内容侧 | `src/world/`、`src/scene/*`、`src/shading/*`、`assets/islands/`、`props.siprop` 新网格、3 岛 3 风格、可通关路线 | CP1：`island_01.ini` + 首岛海图数据 + `hero` 模型 |
| **C** | **导航与界面**（罗盘 / 交互提示 / `M` 实时海图 / 迷雾图钉 / 音效占位 / 演示脚本） | **组员 B** | M12、M13 的界面与音频侧 | `src/ui/NavOverlay.*`、`src/ui/MapView.*`、`src/audio/Audio.*`、`docs/DEMO_SCRIPT.md` | CP1：罗盘 + 占位海图（`--demo-ui`） |

**为什么这样分**：

- **A 路线给主线（我）**：`Renderer` / `Passes` / `Camera` / 每帧常量是三人共用的「总装车间」，必须由最熟悉渲染器、且负责最终合并的人持有；同时 `GameSession` 是 B、C 两个模块的汇合点，放在主线手里能让契约和接线最快收敛。
- **B 路线给组员 A**：`Terrain / Vegetation / Props / RampBaker / tools/bake_props.py` 是一整套「场景数据生成」管线，**几乎不碰 `Renderer.cpp`**，可以独立改、独立用 `--dump-world` / 离线预览验证；同时「一岛一风格」和「海→山」关卡内容天然是一件事。
- **C 路线给组员 B**：界面是独立新模块（`NavOverlay` 自持 PSO/VB/SRV），输入是 `NavState` 纯数据，**在 A、B 没做完之前就能用 `--demo-ui` 假数据把全套 UI 做出来**，是三路里前置依赖最少的。
- 弹性条款：某路提前完成后优先接管对方的验收/工具（C 完成后可接 B-08 校验工具；B 完成后可接 A-05 船感调参）；如 A 路线吃紧，B-03（hero/boat 拆分）与 A-08（多岛接线）由我直接兜底。

### 0.2 依赖关系（谁等谁）

```
                 ┌───────────────────────────┐
                 │  路线 A（我）：操控/相机/船  │
                 │  GameContract.h  GameSession│
                 └───────┬───────────┬───────┘
         keymap/NavState │           │ 调 WorldRuntime / 调 NavOverlay
                         ▼           ▼
   ┌──────────────────────────┐   ┌──────────────────────────┐
   │ 路线 B（组员A）：世界内容  │──▶│ 路线 C（组员B）：导航界面  │
   │ IslandDesc / MapBaker     │   │ NavOverlay / 罗盘 / 海图   │
   │ StylePack / Route / 事件   │   │ 提示 / 迷雾图钉 / 音频     │
   └──────────────────────────┘   └──────────────────────────┘
        B 给 A：SurfaceQuery、Interactable/Event、BuildIslandCpu、StylePack、hero/boat 网格
        B 给 C：IslandMapData（底图 + 迷雾）、地标、事件
        A 给 C：NavState（实时位姿 / 目标 / 提示 / canBoard / canLand）
        C 给 A：UpdateInput（地图开关与交互）、Build/Render 调用
```

三条路都可以**从 CP0 同一天开工**：A 先落契约和空壳 hook，B 先出数据与首岛海图，C 先用 `--demo-ui` 做 UI；硬依赖集中在 **CP1（骨架）** 之后逐步替换假数据。

### 0.3 时间节奏（建议 5 个迭代，可按课表压缩）

| 迭代 | 内容 | 建议时长 | 出口 |
|---|---|---|---|
| **W0** | CP0 契约冻结 + 脚手架 | 2~3 天 | tag `cp0-base`：main 可跑、画面与 M7 一致、三方分支可开 |
| **W1** | 三条路各自最小可用 | 5 天 | **CP1** `cp1-nav-skeleton`：`--demo-nav` 下罗盘 + 首岛海图 |
| **W2** | 角色行走 + 路线/交互 + 交互提示 | 5 天 | **CP2** `cp2-m8-walk`：M8 验收通过 |
| **W3** | 驾船/航迹/上下船 + 3 岛 3 风格 + 完整海图 | 5 天 | **CP3** `cp3-sail-summit`：M9 / M10 主流程通过 |
| **W4** | 收口：多岛可达、音效占位、演示脚本、性能复测 | 5 天 | **CP4** `cp4-m13-demo`：M11~M13 收口 |

> 总计约 4.5 周；若答辩/考试紧张，可把 W1~W4 各压到 2~3 天（先保 A 路线 + C-02/C-04，B 的两套新风格可降到 2 套风格包 + 简化关卡），但 **CP0 不能省**。

---

## 1. 路线 A：操控与相机内核（负责人：我）

### 1.1 目标

把「轨道展示相机 + 静态小船道具」升级为 **「可操控角色 + 风之杖 HD 式跟拍相机 + 可驾驶船 + 上下船闭环」**，并由主线把 B / C 的模块接进 `Renderer`，守住共享文件、每帧常量与设备丢失重建。路线级验收：**能上船 → 绕岛 → 靠岸 → 下船 → 走到山顶 → 回船**，全程 Follow 相机顺滑、无穿模、不抖。

### 1.2 负责人建议

- **我**：持有 `Renderer` / `Passes` / `Camera` / `Props` 使用方 / `main.cpp` / `FrameConstants.h` / `SharedTypes.h` / 全部 `.hlsl`；同时担任 **集成 owner**（CP 合入裁决、`vcxproj` 冲突并集、契约头文件维护、`PERFORMANCE.md` 复测回填）。

### 1.3 负责模块 / 文件边界

| 权限 | 路径 |
|---|---|
| **拥有（别人不得直接改）** | `src/core/*`、`src/render/*`（含 `Renderer.*`、`FrameConstants.h`、`GpuProfiler.*`）、`src/passes/*`、`src/scene/Camera.*`、`shaders/*`、`src/main.cpp`、`src/gameplay/*`（**新增**：`GameContract.h`、`GameSession.*`、`GameInput.*`、`PlayerController.*`、`BoatController.*`、`BoatWake.*`）、`docs/PERFORMANCE.md`、`docs/COLLABORATION.md`、`docs/STATUS.md`、根 `README.md`、`.github/*` |
| **只读使用** | `src/world/*`（B）、`src/scene/Terrain.*`、`src/scene/Vegetation.*`、`src/scene/Props.*`（B）、`src/ui/NavOverlay.*`（C）、`src/audio/*`（C） |
| **合并时维护** | `StylizedIsland.vcxproj`（各路线追加自己的条目，冲突由我取并集）、`CMakeLists.txt`（GLOB 无需逐文件登记） |

### 1.4 议题清单

| ID | 议题标题 | 内容与交付 | 依赖 | 目标 CP |
|---|---|---|---|---|
| **A-01** | `feat(gameplay): 契约与玩法壳` | 落 `src/gameplay/GameContract.h`（§4.3 草案）；`GameSession` 空壳；`Renderer` 预留 B/C 的调用点（`WorldRuntime`、`NavOverlay::CreateGpu/UpdateInput/Build/Render`、hero/boat 动态实例、SRV 槽位、`ActivateIsland`）；`--demo-nav` / `--demo-ui` / `--island=N` / `--style=N` / `--start=boat` 开关；**默认仍走 Orbit，画面与 M7 一致** | 无 | **CP0** |
| **A-02** | `feat(input): 动作映射层` | `src/gameplay/GameInput.*`：`MoveAxis / LookDelta / Zoom / Interact / Sprint / ToggleMap / ToggleCamera / Back`；键位表见 §4.4；XInput 手柄为可选（`xinput.lib`，SDK 系统库）；`Esc` 优先关地图/取消，其次退出 | A-01 | CP1 |
| **A-03** | `feat(camera): Follow 跟拍相机` | `Camera` 增 Follow 模式：目标 = 角色/船；吊臂（距离/高度/pitch）、RMB 环绕、滚轮推拉、松手 1.2 s 后缓慢回正；航行时拉远 + FOV 随速微增 + 轻微浪涌浮动；沿吊臂采样 `Terrain::HeightAt` 做防穿地；`C` 切 Orbit/Follow；**"相机静止 → TAA 冻结"的 `viewProj` 比较判据保持有效** | A-01, A-02 | CP1 最小 / CP2 完成 |
| **A-04** | `feat(player): 角色控制器` | `PlayerController`：胶囊（r 0.35 / h 1.6）、贴地行走 4.2 / 跑 6.4 m/s、坡度 ≤38°、台阶 0.45 m、涉水 ≤0.8 m 阻挡；通过 `WorldRuntime::QuerySurface` 取含覆盖层（台阶/桥/栈道）的高度与可走性；落地时驱动 `hero` 动态实例（位置/朝向/简单步行摆动） | A-01、B-01、B-03、B-05（覆盖层） | CP2（**M8**） |
| **A-05** | `feat(boat): 船驾驶与动力学` | `BoatController`：`W/S` 油门（前进/倒车）、`A/D` 舵角（平滑）、惯性/阻力/转向角速度随速、转弯侧倾、随浪横摇/纵摇；吃水 0.9 m，浅滩搁浅可倒车脱困；靠岸判定写 `NavState.canLand`；`boat` 从静态实例改为动态实例绘制（`PropPass` 动态实例路径 + 描边 + 接触阴影兼容）；绕岛一周 ≈ 40~60 s | A-01、B-03、B-06 | CP3（**M9**） |
| **A-06** | `feat(water): 船尾航迹泡沫` | `WaterPass` 新增 b1 常量 `WakeConstants`（24 点环形缓冲，0.12 s 采样、寿命 2.5 s、400 B→512 B 对齐）；`Water.hlsl` 画渐隐弧形航迹；原 `waterFx` 船位泡沫环保留并兼容；**不动 `PerFrameConstants`** | A-05 | CP3（**M9**） |
| **A-07** | `feat(gameplay): 上下船状态机与镜头过渡` | `GameSession` 状态 `OnFoot / Sailing / Transition`；`E` 上/下船（上船：距船 < 2.6 m；下船：`canLand`）；0.6~0.9 s 位置/镜头过渡（不切黑屏）；`R` 回最近存档点/出生点；登顶 `SummitReached` 事件 → 相机拉远环绕；切岛/传送/传送后重置 TAA 历史（`m_taaHistoryValid = false`） | A-04、A-05、B-06 | CP3（**M9/M10**） |
| **A-08** | `feat(render): 多岛切换与风格包接线` | `Renderer::ActivateIsland(id)`：销毁当前岛 GPU 资源 → `WorldRuntime::BuildIslandCpu` → 换 Ramp/风格 → `CreateGpu`（复用 `CreateSceneResources` 路径与设备丢失同一套）；把 `StylePack` 的天空/雾/光/水色写进 `pfc` 与 `Water.hlsl`（新增字段由 A 落并同步双端 `static_assert`）；**只保留当前岛 GPU**，VRAM 不随切岛累积 | B-04、B-07 | CP3 |
| **A-09** | `chore(integration): 集成、质量门与复测` | 每 CP 的合入顺序裁决（B → A → C → docs）、`vcxproj` 冲突并集、构建/DXC 守护、打 CP tag；更新 `PERFORMANCE.md` 复测表与 `WORKLOG.md`；`F9` / `--test-device-lost` 回归（所有新增 GPU 资源可重建）；演练后角色/船位置与进度不丢 | 全部 | CP1~CP4 |

### 1.5 路线 A 验收标准

- **M8（CP2）**：启动默认 Follow（`C` 切 Orbit，Orbit 下 M5b 展示机位与操作仍可用）；键盘角色可在首岛任意可行走处行走，坡度/台阶/涉水/边界拦截正确；桥/台阶/栈道可走上、不穿模；相机跟随顺滑、不穿地形；**静止 3 s 画面零变化（TAA 冻结不回退）**；≥2 人实机手感确认。
- **M9（CP3）**：从码头驾船绕岛一周 ≤ 60 s 不卡死；搁浅可倒车脱困；**靠岸 → `E` 下船 → 行走 → `E` 上船** 连续 3 次无错；航迹连续成弧、2.5 s 渐隐；多岛 `--island=1/2/3` 切换 < 1.5 s，稳定后切岛 VRAM 不逐岛累积（波动 ≤ 16 MB）；航行中 `F9` 重建后位置/状态保留、无花屏。
- **性能**：1080p / RTX 3060 Laptop 下整帧 GPU ≤ 4.0 ms、CPU 提交 ≤ 8 ms；`PERFORMANCE.md` 更新。
- **代码**：Release exit 0、无新增 warning；着色器改动必须过 DXC（`ps_6_5/6_0`、`vs_6_5/6_0`）并同步 `bin/shaders`；每 CP 产出可演示版本。

---

## 2. 路线 B：世界与关卡内容（负责人：组员 A）

### 2.1 目标

- 把「硬编码单岛」变成 **数据驱动的世界**：`assets/islands/*.ini`（自研极简解析，无第三方依赖）→ 3 座岛、3 套风格包、可回访状态。
- 做出一条 **「海 → 山」首岛通关路线**：码头 → 林道 → 台阶 → 木桥 → 栈道 → 山顶鸟居，含 ≥3 种风之杖式小机关与登顶完成条件。
- 明确下游切面：给 A 提供 **可行走面查询 / 交互物与事件 / 多岛 CPU 生成 / 风格包**；给 C 提供 **海图底图 + 迷雾 + 地标**；给 A 提供 **`hero` 占位模型** 并把 `boat` 移出静态摆放。

### 2.2 负责人建议

- **组员 A**：负责 `src/world/` 新模块与 `src/scene/*`（Terrain / Vegetation / Props）、`src/shading/RampBaker.*`、`assets/islands/`、`tools/bake_props.py` 与 `assets/props.siprop`。这条线要写程序化生成 + 关卡数据 + 自检工具，**不碰 `Renderer.cpp`**（GPU 上传只调现成的 `CreateGpu/DestroyGpu`，由 A 的 `ActivateIsland` 驱动）。

### 2.3 负责模块 / 文件边界

| 权限 | 路径 |
|---|---|
| **拥有（别人不得直接改）** | `src/world/*`（**新增**：`IniDoc.*`、`IslandDesc.*`、`WorldDesc.*`、`WorldRuntime.*`、`StylePack.*`、`MapBaker.*`、`Route.*`、`Interactable.*`）、`src/scene/Terrain.*`、`src/scene/Vegetation.*`、`src/scene/Props.*`、`src/shading/RampBaker.*`、`assets/islands/*.ini`、`assets/props.siprop`、`tools/bake_props.py`、`docs/ASSETS.md` |
| **只读使用** | `src/gameplay/GameContract.h`（A 所有）、`src/core/Uploader.h` 等 core 接口、`docs/PLAN.md` §9 |
| **允许的小改（需在 PR 说明）** | `docs/WORKLOG.md` 末尾追加；`StylizedIsland.vcxproj` 追加自己新增的源文件 |

### 2.4 议题清单

| ID | 议题标题 | 内容与交付 | 依赖 | 目标 CP |
|---|---|---|---|---|
| **B-01** | `feat(world): 世界数据底座` | `src/world/IniDoc.*`（`[section]`、`key=value`、UTF-8、`#`/`;` 注释、未知键 WARN 不崩）；`IslandDesc`（id/name/style/seed/center/radius/worldSize/dock/spawn/summit/landmarks）；`assets/islands/island_01.ini` **从现行硬编码 1:1 导出**（保证首岛外观不变）；`WorldRuntime` 骨架与 `BuildIslandCpu`（首岛等价 no-op）；`--dump-world` | A-01（契约） | **CP0/CP1** |
| **B-02** | `feat(map): MapBaker 首岛海图数据` | `src/world/MapBaker.*`：512² RGBA8 底图（**R=陆地掩码，G=等深/等高线稿，B=高程，A=深浅/装饰**）+ 256² R8 迷雾掩码 + 地标列表，输出 `IslandMapData`（§4.3）；`RevealFog`（探索半径 70 m、距岛心 300 m 内整岛显形）；先出首岛，让 C 能开工；附 `tools/` 离线对照脚本（可 Python，仅校验用，**运行时必须 C++ 生成**） | B-01 | **CP1**（C 的关键输入） |
| **B-03** | `feat(props): 动态实体拆分（hero 模型 + boat 移出静态摆放）` | `tools/bake_props.py` 程序化生成 `hero`（Q 版：头 + 身体 + 披风/帽，圆润低模 ~600 三角，顶点色 + Cel 行号），重烘 `assets/props.siprop`（**脚本改动与产物同 PR 提交**）；`Props::Place(..., bool excludeBoat)` 与 `BoatMeshIndex() / HeroMeshIndex()`；静态实例数量/三角统计正确；不动 `PropPass` | 独立（依赖 B-01 之前也可） | **CP1**（A 的关键输入） |
| **B-04** | `feat(style): StylePack 与 Ramp 调色板切换` | `src/world/StylePack.*`：`shrine`（等价现状）+ 新增 2 套（建议 `fishing_village` / `snow_hotspring`，或按组内喜好换 `volcano`）；字段：Ramp 8 行调色板参数、sky/sun/ambient/fog、water 调色、植被密度与种类、道具集合与摆放权重；`RampBaker::BuildForStyle`（默认 LUT 与现版**逐字节一致**）；`--style=N` 预览 | B-01 | CP2（首包）/ CP3（两套新包） |
| **B-05** | `feat(level): 首岛「海→山」路线与可行走面` | `src/world/Route.*`：路线折线（码头→林道→台阶→木桥→栈道→山顶），覆盖层段（stair / bridge / boardwalk 的高度函数 + 边界 + 挡墙）；`WorldRuntime::QuerySurface(x,z)` 返回 `SurfaceInfo{height, depth, kind, walkable, landing}`；与 `Terrain` 高度无缝衔接、避开现有道具（木桥/石灯已有摆放）；桥/栈道下方可通行或明确阻挡 | B-01、A-01 | CP2 |
| **B-06** | `feat(world): 可交互物、事件、通关与存档` | `src/world/Interactable.*`：≥3 种（石灯点燃 / 可击碎岩石 / 可推动石块 / 风向石碑中选，建议前三种）；状态 `Locked → Available → Done` 与前置解锁链；`NearestInteractable(pos, dist)` 返回 `promptKey`（`LIGHT/BREAK/PUSH/...`）；`WorldEvent` 队列（`InteractableChanged/IslandDiscovered/SummitReached/Collected/SavePoint/ObjectiveChanged`）；登顶判定（到山顶区域 + 必经交互完成）；存档点（激活石灯保存内存快照，可选写 `bin/progress.ini`）；`--verify-route` 自检 | B-05、A-07（契约） | CP2 起 / CP3 完成 |
| **B-07** | `feat(world): 多岛与三岛世界` | `WorldDesc` / `WorldRuntime` 管 ≥3 岛（岛心相距 700~1200 m，各自独立 seed / radius / style）；`BuildIslandCpu` 真生成 Terrain / Vegetation / Props；切岛后回访状态保留（已发现 / 交互状态 / 通关）；岛间海面无缺口（解析平面天然覆盖，重点检查远岛可见性 / 雾 / 显存） | B-04、B-05、B-06、A-08 | CP3 |
| **B-08** | `feat(world): 关卡校验工具与内容说明` | 把 `--verify-route` 扩成全岛扫描（主路线连通、每段可走、交互链可解、无越界/卡死点，输出 PASS/FAIL 列表）；在 `WORKLOG` / `ASSETS` 写清岛屿与关卡数据怎么改（给后续组员） | B-05、B-06、B-07 | CP3/CP4 |

### 2.5 路线 B 验收标准

- **首岛等价**：`island_01.ini` + `shrine` 风格下，地形高度场与 M7 完全一致（同 seed 高度场哈希比对），默认 Orbit 截图对比无预期外差异。
- **海图数据（CP1 就交）**：`IslandMapData` 轮廓与实机/地形高度抽样一致（抽 100 点陆地掩码一致率 ≥ 98%）；地标像素坐标误差 ≤ 4 m。
- **风格（CP3）**：`--island=1/2/3` 三套风格一眼可辨（色板 / 植被 / 道具 / 天空雾水至少 4 项不同），各留一张 1080p 截图。
- **关卡（CP3）**：`--verify-route` 对三岛全部 PASS；人工「码头下船 → 登顶」3 次成功、全程无穿桥/掉出地图/卡死；≥3 种交互物可用，事件不重复触发；登顶仅触发 1 次 `SummitReached` 并置通关标记；同进程内回船/回访状态保留。
- **资源**：重烘 `props.siprop` 后文件大小合理（目标 ≤ 2.5 MB）、OBJ 级三角增量 ≤ 2k；全量加载后显存在 1080p 下仍 ≤ 512 MiB（3 岛只保当前岛 GPU，由 A-08 保障）。
- **工具**：`--dump-world`、`--verify-route` 不依赖 Python 运行时（Python 仅作离线校验）。

---

## 3. 路线 C：导航与海上一体化界面（负责人：组员 B）

### 3.1 目标

- 在不破坏现有 HUD 性能面板（FPS / GPU / VRAM / 三角 / DC）的前提下，做出 **风之杖式导航界面**：顶部罗盘带 + 目标方位、屏中交互提示与登顶/发现/收集反馈、`M` 键**实时海图**（岛屿轮廓 / 等深线 / 船位朝向 / 地标 / 迷雾 / 图钉 / 缩放平移）。
- 接入事件驱动的**音效占位**，并产出 **10~15 分钟演示脚本**（M13 的界面与演示侧）。
- 全程可用 `--demo-ui` 假数据独立开发，不阻塞于 A / B。

### 3.2 负责人建议

- **组员 B**：负责 `src/ui/*`（`Hud.*`、`BitmapFont.*` 与新增 `NavOverlay.*`、`MapView.*`）、`src/audio/*`（新增）、`assets/audio/`、`docs/DEMO_SCRIPT.md`、UI 截图归档。界面是**自包含新模块**（自持根签名 / PSO / VB / 2 张 SRV），只需 A 在 `Renderer` 里预留调用点（CP0 已做）。

### 3.3 负责模块 / 文件边界

| 权限 | 路径 |
|---|---|
| **拥有（别人不得直接改）** | `src/ui/*`（含 `Hud.*`、`BitmapFont.*`、**新增** `NavOverlay.*`、`MapView.*`）、`src/audio/*`（**新增** `Audio.*`）、`assets/audio/*.wav`（可选占位音频）、`docs/DEMO_SCRIPT.md` |
| **只读使用** | `src/gameplay/GameContract.h`（A）、`src/core/Input.h`、`core/DescriptorHeap.h`、`core/FrameResources.h`（`UploadArena`）、`shaders/Hud.hlsl`（如需改，需 A 在 PR 里改，C 提需求） |
| **允许的小改（需在 PR 说明）** | `docs/WORKLOG.md` 末尾追加；`StylizedIsland.vcxproj` 追加自己新增的源文件；`docs/PERFORMANCE.md` 的 UI 帧时数据由 A 代填（C 在 PR 给实测） |

> `Hud.*` / `BitmapFont.*` 属于 C，但 `Renderer::ComposeHudData` 里性能面板的文字由 A 维护；C 改 `Hud` 的绘制接口时**不得改变现有性能面板的排版与内容**（只做向后兼容的扩展：导出字体 SRV、公开追加图元的方法）。**C-01 起界面已中文化**：上屏文案统一放 `src/ui/UiText.h`，位图字体扩为 1024² 图集（ASCII 5×7 + GDI 宋体 12/16/24 px 点阵）；A 在 `ComposeHudData` 新增/修改文字时请用 `UiText::*` 并在 `UiText.h` 加条目（`Vocabulary()` 会自动把汉字收进图集），不要直接写上屏英文或宽字符字面量；`promptKey` 等契约值保持英文。

### 3.4 议题清单

| ID | 议题标题 | 内容与交付 | 依赖 | 目标 CP |
|---|---|---|---|---|
| **C-01** | `feat(ui): NavOverlay 框架与资源接入` | 新增 `src/ui/NavOverlay.*`：`CreateGpu(device, compiler, srvHeap, hud, rtvFormat)` 自分配 2 张 SRV（底图 512² RGBA8、迷雾 256² R8，直接 `srvHeap.Allocate(2)`，参照 `PostPass`）、自持根签名 / PSO / VB 上传（复用 `UploadArena`）；`UpdateInput(const Input&, NavState&, float dt)`、`Build(const NavState&, const WorldEvent*, uint32_t)`、`Render(list, arena, srvHeap, w, h)`；`Hud` 导出字体 SRV；`--demo-ui` 假数据模式（假位姿沿圆圈移动、假事件）；**不干扰性能面板** | A-01（调用点）、A-02（键位） | **CP0 壳 / CP1 可用** |
| **C-02** | `feat(ui): 罗盘带与目标方位` | 顶部水平罗盘：刻度 + N/E/S/W + 当前朝向（步行 = 相机 yaw，航行 = 船 yaw 或相机 yaw，按 `NavState.viewYaw`）+ 目标岛标记与距离 + 目标方位用契约 `BearingFromDir`（0=北=-Z，东=+X）；1080p 基准、按分辨率缩放 | C-01、B-02、A-03 | CP1 |
| **C-03** | `feat(ui): 交互提示、目标指引与事件反馈` | 屏中下 `[E] BOARD / LAND / LIGHT / BREAK / PUSH`（读 `hasPrompt/promptKey`）；目标在屏外时屏幕边缘箭头；`WorldEvent` → 横幅队列（`SUMMIT REACHED` / `NEW ISLAND` / `COLLECT 2/8` / `SAVED`），2.5 s 渐隐、不遮挡性能面板；登顶横幅 + 光柱（光柱由 A/B 在 3D 里做，C 只做文字/图标） | C-01、B-06、A-07 | CP2 |
| **C-04** | `feat(map): M 键实时海图（基础）` | 全屏半透明海图：B 的 512² 底图（轮廓/等深线/等高线）+ 玩家/船位与朝向箭头 + 地标图标 + 目标标记 + 指北 + 图例/标题；滚轮缩放 0.5~3×、鼠标左键拖动或方向键平移、`M`/`Esc` 关闭；**开图时暂停操控**（A 读 `mapOpen` 冻结角色/船，世界继续渲染）；切岛自动刷新底图与地标 | C-01、B-02、A-07（实时位姿） | CP2 基础 / CP3 完成 |
| **C-05** | `feat(map): 迷雾、图钉与发现状态` | 迷雾掩码叠加显示（读 B `FogMask` 256²，放大平滑）；鼠标左键放钉 / 右键删钉（上限 8 个，与 `NavState.pins` 同步）；已发现岛/地标/收集状态；标注 `YOU ARE HERE` 与 `OBJECTIVE`；关图再开不重置（同进程） | C-04、B-02、B-06、B-07 | CP3 |
| **C-06** | `feat(audio): 音效占位（事件驱动）` | `src/audio/Audio.*`：XAudio2（`xaudio2.lib`，SDK 自带）优先，失败退化 `PlaySound`（`winmm.lib`）；事件 → 音效映射：交互成功、开/关图、上/下船、登顶、收集、发现；`assets/audio/*.wav` 缺失或无声卡**静默降级不崩**；不阻塞主循环 | A-07、B-06 | CP4 |
| **C-07** | `docs(demo): 演示脚本、UI 截图与性能数据` | `docs/DEMO_SCRIPT.md`：10~15 分钟演示流程（默认启动 → 上船 → 绕岛 → 靠岸下船 → 登山解谜 → 登顶反馈 → `M` 海图/图钉 → 换岛）；UI 截图归档（罗盘 / 提示 / 海图 / 登顶）；给 A 的 UI 帧时与 VRAM 增量实测数据（回填 `PERFORMANCE.md`） | C-02~C-06、A-09 | CP4 |

### 3.5 路线 C 验收标准

- **布局**：1920×1080 / 1280×720 / 2560×1440 三档下罗盘、提示、海图均不重叠、不越界、不被裁切（1080p 为基准，其他档等比缩放）。
- **罗盘**：转向平滑无跳变；目标方位与契约函数误差 < 3°；航行/步行/开图切换无残留。
- **提示**：仅在可交互时出现（距离/状态门控），不闪烁；登顶 / 发现 / 收集 / 存档横幅各出现一次、不叠加刷屏。
- **海图**：玩家/船点与实机位置一致（截图对照误差 ≤ 8 m，约 1.7% 图幅）；开图暂停操控、`M`/`Esc` 关闭、图钉上限行为正确；切岛后底图/地标刷新；迷雾随移动揭示、同进程关图再开保持。
- **HUD 性能面板**：内容与排版不变；`F1` 显隐 HUD 时导航叠层走同一开关（或独立约定，需在 PR 说明）；`O/B/N/T` 与 `F9` 重建后 UI 正常（底图/迷雾/罗盘可恢复）。
- **性能**：UI 增量 ≤ 0.3 ms GPU、≤ 0.3 ms CPU（1080p）；显存增量 ≤ 4 MiB。
- **音频**：事件触发播放正确；缺 WAV / 无音频设备不崩、不卡帧。

---

## 4. 协作接口（输入/输出、依赖、契约、检查点、冲突处理）

### 4.1 分层与依赖方向

```
core  ← render/passes ← gameplay（GameSession：角色/船/相机 + 调 world + 调 ui）
core  ← scene ← world（只产出/更新 CPU 数据与查询，不碰 GPU 状态机）
core  ← ui、audio（只读 GameContract.h 的 POD，不 include scene/world/gameplay 实现）
```

**硬规则**（沿用 `COLLABORATION.md` 的模块边界并外推）：

| 层 | 允许 include | 禁止 include |
|---|---|---|
| `src/gameplay/`（A） | `core`、`render`、`world`、`ui`、`audio`、`scene/Camera.h`、`GameContract.h` | —（它是总装层） |
| `src/world/` + `src/scene/`（B） | `core`、`scene`、`GameContract.h` | `render`、`passes`、`gameplay`、`ui` |
| `src/ui/`、`src/audio/`（C） | `core`、`GameContract.h`、`shaders/Hud.hlsl`（通过既有 PSO） | `scene`、`world`、`gameplay`、`render` |
| `GameContract.h` | 只 include `<cstdint>` `<cmath>` `<DirectXMath.h>` | 任何项目头 |

### 4.2 共享文件归属矩阵

| 文件 | 归属 | 其他路线怎么改 |
|---|---|---|
| `src/render/Renderer.*`、`src/render/FrameConstants.h`、`shaders/common/SharedTypes.h`、`src/main.cpp`、`src/passes/*`、`shaders/*.hlsl` | **A** | 只读；需加字段/钩子时开 issue 标 `contract` 或 `handoff`，A 在 main 落一次（≤ 0.5 天），请求方 rebase |
| `src/scene/Camera.*` | **A** | 只读 |
| `src/gameplay/GameContract.h` | **A**（三方评审） | 只能走 §4.7 的 RFC 流程；CP0 后冻结 |
| `src/scene/Terrain.*`、`Vegetation.*`、`Props.*`、`src/shading/RampBaker.*`、`assets/*`、`tools/*` | **B** | 只读；props.siprop 二进制冲突一律取 B 重烘产物 |
| `src/ui/*`、`src/audio/*` | **C** | 只读；`Hud` 只能做向后兼容扩展 |
| `StylizedIsland.vcxproj` | **A 合并时维护** | 各路线在分支里追加自己的条目；**只追加、不重排、不删别人条目**；合并冲突由 A 取并集 |
| `CMakeLists.txt` | A | 已用 GLOB，一般不用改 |
| `docs/WORKLOG.md` | 公共追加 | 各自在**文件末尾**追加带路线前缀的条目（`[A]` / `[B]` / `[C]`）；冲突时保留双方段落 |
| `docs/PLAN.md` / `COLLABORATION.md` / `STATUS.md` / `README.md` / `PERFORMANCE.md` | **A** | 提 issue 或 PR 评论，由 A 改；`PERFORMANCE.md` 的复测数据由 A 回填 |
| `.github/*` | A | 只读 |

### 4.3 接口契约 `src/gameplay/GameContract.h`（草案；CP0 冻结为真实头文件）

> 只放 **POD / 常量 / 纯函数**，三方都 include 这一个头；字段顺序与名字冻结后不得删改，只能按 RFC 追加。

```cpp
namespace si {

// ── 单位与坐标系 ──
// LH（左手系），Y 向上，单位米；海平面 y = 0；世界北 = -Z，东 = +X。
// 航向 yaw：绕 +Y 轴，forward = (sin yaw, 0, cos yaw)，与 XMMatrixRotationY(yaw) 作用于 (0,0,1) 一致。
// 罗盘方位：bearing = atan2(dir.x, -dir.z)，0 = 北，+π/2 = 东。
inline float YawFromDir(float dx, float dz)     { return std::atan2(dx, dz); }
inline float BearingFromDir(float dx, float dz) { return std::atan2(dx, -dz); }

// ── 共享数值（三方不得各写一套魔数） ──
inline constexpr float kSeaLevel          = 0.0f;
inline constexpr float kPlayerRadius      = 0.35f;
inline constexpr float kPlayerHeight      = 1.60f;
inline constexpr float kPlayerWalkSpeed   = 4.2f;    // m/s
inline constexpr float kPlayerRunSpeed    = 6.4f;
inline constexpr float kMaxWalkSlopeDeg   = 38.0f;
inline constexpr float kStepHeight        = 0.45f;   // 自动上台阶高度
inline constexpr float kPlayerWadeDepth   = 0.80f;   // 超过则不可涉水
inline constexpr float kBoatMinDepth      = 0.90f;   // 吃水：船只能在 depth ≥ 0.9 m 航行
inline constexpr float kBoatMaxSpeed      = 9.0f;    // m/s
inline constexpr float kInteractRadius    = 2.5f;
inline constexpr float kBoardRadius       = 2.6f;    // 离船多近可上船

// ── 位姿（A 产出） ──
struct PlayerPose { float x, y, z, yaw; float speed; bool onGround; bool inWater; };
struct BoatPose   { float x, z, yaw; float speed; float rudder; float depth; bool grounded; };

// ── 表面查询（B 产出，A 消费） ──
enum class SurfaceKind : uint8_t { Terrain = 0, Stair = 1, Bridge = 2, Boardwalk = 3, Blocked = 4 };
struct SurfaceInfo {
    float height;       // 脚下表面高度（米）：地形 + 覆盖层取高
    float depth;        // 水深 = kSeaLevel - 地形高度（负 = 在水上）
    SurfaceKind kind;
    bool walkable;      // 是否可站立（坡度/挡墙已判定）
    bool landing;       // 是否允许靠岸下船
};
struct InteractInfo {
    bool valid; float x, y, z; float dist;
    const char* promptKey;  // 英文大写 ASCII："LIGHT" / "BREAK" / "PUSH" / ... 由 C 上屏
    bool canUse;
};

// ── 世界事件（B 产出；A 分发，C 显示） ──
enum class EventType : uint8_t {
    InteractableChanged = 1, IslandDiscovered, SummitReached, Collected, SavePoint, ObjectiveChanged
};
struct WorldEvent { EventType type; uint8_t islandId; uint16_t id; float x, y, z; float param; };

// ── 海图数据视图（B 产出，A 转交，C 只读） ──
struct LandmarkPin { float x, z; uint8_t kind; uint8_t discovered; uint16_t id; };
struct IslandMapData {
    static constexpr uint32_t kMapRes = 512;   // 底图 RGBA8：R=陆掩码, G=线稿(等深/等高), B=高程, A=深浅/装饰
    static constexpr uint32_t kFogRes = 256;   // 迷雾 R8：0=未探明 255=已探明
    static constexpr uint32_t kMaxLandmarks = 32;
    const uint8_t* baseRGBA;   // 512*512*4，由 WorldRuntime 持有，帧内有效
    const uint8_t* fog;        // 256*256
    float originX, originZ;    // 底图左上角（像素 (0,0)）对应的世界 XZ
    float spanX, spanZ;        // 底图覆盖的世界宽度（米）：= 2*(radius + 60)
    uint32_t islandId;
    uint32_t landmarkCount;
    LandmarkPin landmarks[kMaxLandmarks];
};
// 像素↔世界：worldX = originX + (px + 0.5)/512 * spanX；worldZ = originZ + (py + 0.5)/512 * spanZ
// （py 向下 = +Z 增大 → 地图上方是北 = -Z）

// ── 导航状态（A 每帧填写，C 消费；C 的地图 UI 状态回写其中） ──
struct MapPin { float x, z; uint8_t kind; };
struct NavState {
    float timeSeconds; uint32_t screenW, screenH;
    PlayerPose player; BoatPose boat;
    bool onBoat; bool canBoard; bool canLand;
    int activeIsland, objectiveIsland;
    float objectiveX, objectiveZ, objectiveDist, objectiveBearing;
    float viewYaw;                 // 罗盘对齐：步行=相机 yaw，航行=船 yaw
    bool hasPrompt; const char* promptKey;   // "BOARD"/"LAND"/"LIGHT"/"BREAK"/"PUSH"/nullptr
    bool mapOpen; float mapZoom; float mapPanX, mapPanY;
    MapPin pins[8]; uint8_t pinCount;
    const IslandMapData* map;      // 当前岛海图（nullptr = 未加载完，C 画占位）
    bool showCompass;
};

}  // namespace si
```

**其余数据约定**：

| 约定 | 内容 |
|---|---|
| `assets/islands/island_XX.ini` | UTF-8；`[section]` + `key=value`；`#` / `;` 注释；未知键打 WARN 忽略不崩；数值**一律用 '.' 小数点、逗号分隔**；由 `src/world/IniDoc.*` 解析（**不引 JSON/TOML 库**）。章节建议：`[island]`、`[style]`、`[route]`、`[landmark.NN]`、`[interact.NN]` |
| 存档 | 运行期状态在 `WorldRuntime` 内存里；可选持久化 `bin/progress.ini`（键值与 `island_XX.ini` 同风格），损坏则 WARN 并回退全新进度 |
| 世界坐标 | 玩法层全部用世界米（XZ 平面）；`Terrain` 为岛局部坐标（岛心在原点），`center` 平移由 `WorldRuntime` / 渲染侧完成；统一 `WorldRuntime` 入口换算 |
| 群岛尺度 | 岛半径 ≈ 192 m（现状 `kWorldSize = 384`）；岛间距 700~1200 m；海面 `y = 0` 为全局解析平面 |
| 交互物 id | `<islandId>_<kind>_<序号>`，如 `1_lantern_03`；事件里的 `id` 用 `uint16_t` 序号，字符串仅用于数据文件与日志 |
| 风格包 | `StylePack` 视觉字段（Ramp 8 行、sky/sun/ambient/fog、water、植被/道具权重）由 B 定义；**写进 `pfc` / 着色器新字段的动作由 A 做**（改 `FrameConstants.h` + `SharedTypes.h` + 双端 `static_assert`） |
| 动态船 / 主角网格 | `props.siprop` 中网格名固定为 `boat`、`hero`；`hero` 本地 +Z 为正面，脚底原点在 y=0；`Props::Place(..., excludeBoat=true)` 时 `boat` 不进静态实例（由 A 动态绘制） |
| 随机性 | 世界生成只用固定 seed（写在 ini），**玩法物理/UI 不用全局 `rand()`**；时间步 `dt` 上限 0.05 s |

### 4.4 每帧调用顺序与键位约定（必须遵守；A 落代码，B/C 按此假设）

```cpp
// main.cpp [A]
if (input.WasPressed(VK_ESCAPE) && !renderer.HandleBack()) window.RequestQuit();  // Esc：先关图/取消，再退出

// Renderer::Frame [A]
// 1) gameSession.Update(dt, input)
//    a. nav.Overlay.UpdateInput(input, navState, dt)     [C 的代码，A 调]：M 开关图 / 图内缩放平移放钉 / Esc
//    b. gameInput.Update(input, navState.mapOpen)        [A]
//    c. if (!mapOpen) { player.Update(QuerySurface) ; boat.Update() ; 交互键 E }   [A]
//       —— 开图即冻结角色/船操控（世界仍渲染），关图恢复
//    d. world.Update(dt, playerPose, boatPose, interactPressed)   [B 的代码，A 调]
//    e. 取出 world.Events()：A 用（存档/相机/切岛请求），同时转交给 C（Build 参数）
//    f. camera.Update（Follow / Orbit）                  [A]
//    g. 填 pfc（boat 矩阵、wake、风格参数）与 NavState    [A]
// 2) 场景 Pass + 后处理（TAA 等）保持不变                   [A]
// 3) HUD pass：m_hud.Build/Render（性能面板）→ nav.Build(navState, events, n) → nav.Render(...)  [C 的 Build/Render]
//    退出 HUD 时两者一起隐藏
```

**键位表**（`A-02` 落地；`C` 的 `UpdateInput` 只在「按 `M` 开图 / 图已打开」时消费滚轮与鼠标左键，其余时间鼠标归 A 的相机）：

| 模式 | 按键 / 鼠标 | 动作 |
|---|---|---|
| **Follow · 步行**（M8 起默认） | `W A S D` / `Shift` | 移动 / 跑（4.2 / 6.4 m/s） |
| | 鼠标右键拖动 / 滚轮 | 环绕相机 / 推拉（松手 1.2 s 后回正） |
| | `E` | 交互：上船 `BOARD`、点燃 `LIGHT`、击碎 `BREAK`、推动 `PUSH` |
| | `M` / `C` / `R` | 开海图 / 切到 Orbit 展示相机 / 回最近存档点（无存档则出生点） |
| **Follow · 航行**（M9 起） | `W / S`、`A / D` | 油门（进/倒） / 舵角（平滑） |
| | 鼠标右键拖动 / 滚轮 | 环绕 / 推拉（航行时相机略拉远、FOV 随速微增） |
| | `E`（满足 `canLand`）/ `M` / `C` / `R` | 靠岸下船 / 开海图 / 切 Orbit / 回最近存档点（船停靠该点水面） |
| **海图打开**（`mapOpen`） | `M` / `Esc` | 关图（`Esc` 优先关图，不退出游戏） |
| | 滚轮 / 左键拖动 / 方向键 | 缩放 0.5~3× / 平移 / 平移 |
| | 左键点图 / 右键点钉 | 放图钉 / 删图钉（上限 8） |
| | — | **开图即冻结角色与船的操控输入**（世界/水/云继续渲染），关图恢复 |
| **Orbit 展示/截图**（`C` 切换） | 右键拖动 / 左键拖动 / 滚轮 / `WASD` / `Q E` / `R` | 环绕 / 平移 / 推拉 / 平移 / 升降 / 相机复位（与 M7 完全一致，保证能复现 M5b 展示机位与截图） |
| **全局**（两种模式都生效） | `F1` `V` `O` `B` `N` `T` `F9` | HUD 显隐 / 垂直同步 / 描边 / Bloom / SSAO / TAA / 设备丢失演练 |
| | `Esc` | 海图打开 → 关图；否则退出 |

> **键位现状（2026-12-28 14:20 起，以上表为 A-02 落地时的历史契约，后续变更以此处为准）**：① 交互键统一 **`E`**（`F` 已废）；② `C` 切 Orbit 与 `Q/E` 升降在游玩态已移除，改由 **`Tab` 漫游镜头** 进出 Orbit 自由相机（`Q` 降 / `E` 升仅在漫游中，`Esc` 三层：海图 → 漫游 → 退出）；③ **游玩态（Follow）相机改为《原神》式鼠标自由视角**（`45246e3`，水平方向 `a82a638` 取反）：光标常驻捕获（隐藏+居中），**鼠标移动直接转镜头、无需按住右键**（俯仰约 -17°~77°，向上看贴地自动抬回），滚轮推拉，步行不回正，航行鼠标空闲 2.2 s 后回正到船尾；海图打开 / 漫游 / 失焦 / 非前台自动释放光标；④ 步行移动为**相机相对**（`viewYaw`），角色 16/s 平滑转身（`83c3c01`）；⑤ 场上只剩唯一可交互石灯（`1_lantern_01` @ `(-20,134)`），装饰石灯已全部移除（`45246e3`）。

### 4.5 接口 I/O 表（提供方 → 消费方 / 最早可用 / 降级）

| 接口 / 数据 | 提供方 | 消费方 | 内容 | 最早可用 | 未就绪时消费方怎么开工 |
|---|---|---|---|---|---|
| `GameContract.h` + `NavState` | A | B、C | §4.3 契约 + `--demo-*` 假数据 | **CP0** | — |
| `Terrain` 高度/法线查询（已有） | 现状 | A | `HeightAt/NormalAt/SplatAt` | 已有 | 直接用 |
| `WorldRuntime::QuerySurface` | B | A | 含覆盖层的 `SurfaceInfo` | CP1（地形）/ CP2（覆盖层） | 先用 `Terrain::HeightAt` 做纯地形行走 |
| `WorldRuntime::NearestInteractable` / `Events` | B | A → C | 交互提示、事件 | CP2 | C 用 `--demo-ui` 假事件；A 用占位交互 |
| `hero` / `boat` 网格拆分 | B | A | `props.siprop` + `Props::Place(excludeBoat)` | **CP1** | A 先用胶囊占位 / 现有静态 boat 网格 |
| `IslandMapData`（含 `FogMask`） | B | A → C | 512² 底图 + 256² 迷雾 + 地标 | **CP1**（首岛） | C 用 512² 占位图（棋盘/纯色）先做交互与叠加 |
| `StylePack` / `BuildIslandCpu` | B | A | 3 岛 3 风格 CPU 数据 | CP2 / CP3 | A 先只接首岛；`--style` 预览用占位 |
| `BoatPose/PlayerPose` 实时位姿 | A | C | `NavState` 每帧 | CP2（真实） | 用 `--demo-ui` 合成位姿（沿圆圈走） |
| `NavOverlay::UpdateInput/Build/Render` | C | A | 输入、绘制 | CP0 壳 / CP1 可用 | A 先不调用（`NavOverlay` 空实现） |
| 音效 `Audio::Play` | C | A（触发） | 事件 → 音效 | CP4 | 可无 |
| `--verify-route` / `--dump-world` | B | 全员 | 关卡/数据自检 | CP2 / CP3 | — |

### 4.6 对接检查点（CP0 ~ CP4）

> 每个 CP 的合入顺序固定：**B（数据/接口）→ A（接线）→ C（消费）→ docs**；由 A 合入、打 tag、更新 `STATUS.md` / `PERFORMANCE.md`。合入后 main 必须是可编译、可运行的版本。

| CP | 目标与主题 | 路线 A（我） | 路线 B（组员 A） | 路线 C（组员 B） | 对接验收动作 | 退出条件 |
|---|---|---|---|---|---|---|
| **CP0** | 契约冻结 + 脚手架（2~3 天） | `GameContract.h` v1、`GameSession` 壳、`Renderer` 全部预留调用点 + `--demo-*`、`NavOverlay` 空实现调用、SRV 槽位、动态 hero/boat 调用点（不生效） | `WorldRuntime` 骨架 + `IslandDesc`/`IslandMapData` 头 + `island_01.ini` 首版 + `props` 拆分的接口声明 | `NavOverlay.*` 空实现（能编译、`CreateGpu` 分配 2 张 SRV、`--demo-ui` 画一个占位框） | 三人拉 `cp0-base` 分支各自编译运行：默认启动与 M7 一致；`--demo-ui` / `--demo-nav` / `--dump-world` 可跑 | 契约评审 30 min 通过；契约冻结；main 绿；三方分支已建 |
| **CP1** | 骨架可见（W1） | A-02 键位层、A-03 Follow 最小可用（可驱动假角色/相机）、`--demo-nav`；接 B 的 hero/boat 网格与 C 的 NavOverlay 空实现 | B-01 首岛数据、**B-02 首岛海图数据**、**B-03 hero/boat 拆分**、B-04 首包整理 | C-01 完成、C-02 罗盘（`--demo-ui`） | 启动 `--demo-nav`：能拖动相机环绕；`M` 打开海图显示**首岛真实轮廓** + 玩家点；罗盘随转向滚动 | 海图底图 = 首岛真实数据；罗盘方向正确；`main` 全绿 |
| **CP2** | **M8 可达**（W2） | A-04 角色控制器（真实行走，先接 Terrain 查询）、A-03 完成、A-07 骨架（可上船静态状态） | B-05 路线覆盖层、B-06 前 1~2 种交互物（石灯）、`QuerySurface` 完整、`--verify-route` 初版 | C-03 交互提示 + 事件横幅、C-04 海图接入**实时位姿** | 启动后角色在首岛行走；走到石灯旁出现 `[E] LIGHT`；按 `E` 触发并出现反馈；打开海图玩家点随行走移动 | **M8 验收通过**；提示与事件链路打通（假数据全部退场） |
| **CP3** | **M9 / M10 主流程**（W3） | A-05 船驾驶、A-06 航迹、A-07 上下船闭环、A-08 多岛切换 + 风格接线 | B-04 两套新风格、B-06 全部交互 + 登顶 + 存档、B-07 三岛世界、B-08 校验工具 | C-04 海图完整、C-05 迷雾/图钉/发现状态 | 驾船绕岛 → 靠岸下船 → 走到山顶 → 登顶反馈 → `M` 看海图（迷雾/地标/图钉）→ `--island=2/3` 切岛与风格 | **M9 验收 + 首岛可通关 + 三岛三风格可见**；`--verify-route` 三岛 PASS |
| **CP4** | **M11~M13 收口**（W4） | A-09 集成回归、性能复测、`F9` 回归、文档定稿、`cp4-m13-demo` 发布 | B-08 工具收尾、数据/关卡文档 | C-06 音效占位、C-07 演示脚本 + 截图 + 性能数据 | 按 `DEMO_SCRIPT.md` 完整走一遍 10~15 分钟流程；主菜单/日志无异常；三档分辨率 UI 正常 | 演示流程走通；`PERFORMANCE.md` 复测回填；`STATUS.md` 更新；无 P0/P1 未关 issue |

### 4.7 冲突处理方式

1. **预防优先**：单 owner 文件 + 只读跨路线；CP0 预留 hook，避免以后临时改 `Renderer.cpp`；PR 小（≤ 600 行）且短命（≤ 5 个工作日）；每天 merge/rebase 一次 `origin/main`；**不顺手格式化/重命名别人的代码**。
2. **文件级并发冲突**：
   - `vcxproj`：只追加条目；冲突由当次合入者取并集，保留双方条目后立刻本地 Release 编译确认；
   - `WORKLOG.md`：各自末尾追加，冲突保留双方段落；
   - `props.siprop` / `assets/islands/*.ini`：只 B 改，冲突取 B 版本（重跑 `bake_props.py`）；
   - 契约/共享文件：见下两条。
3. **必须改别人文件时（handoff）**：先开 issue，标题 `[handoff→owner] 需要你在 xxx 文件加/改 yyy`，写清文件、改动点、期望接口、期望日期；**owner 在 main 上先落一次小提交**（≤ 0.5 天，含编译验证），请求方 rebase 后继续。禁止在 feature 分支里直接改别人 owner 文件后合并。
4. **契约变更（RFC）**：开 issue 打 `contract` 标签，写「字段/签名、原因、影响方（A/B/C）、兼容期」；**三方都评论 LGTM**；A 先在 main 改 `GameContract.h` 并同步受影响的两端编译；另两人**当天 rebase**。原则：**只追加、不改序、不删字段**；破坏性改动只在 CP 窗口内做，并在 tag 说明里写明。
5. **合入顺序与 main 绿线**：每个 CP 内按 **B → A → C → docs** 合；同 CP 内先合的 PR 必须保证 main 可编译（消费方未就绪的代码用开关/`--demo-*` 隔离或保留 stub）。**main 构建红超过 2 小时** → 直接 `git revert` 引入 PR，再另开分支修。
6. **跨路线 bug**：在 issue 里贴复现步骤、日志片段、截图，打 `route:?` 标签，由被影响方先确认，owner 修；不要在别人目录里"顺手修"。
7. **分歧裁决**：接口/边界争议以本文为准；本文未覆盖的问题在 CP 会上三人多数决定，由 A 补进本文（`docs/WORKSTREAMS.md` 变更也走 PR）。
8. **回滚**：所有 PR 必须能独立 `git revert` 而不破坏他人功能；禁止对 `main` force push；回退不走 rewrite。

---

## 5. GitHub 协作安排

### 5.1 仓库设置（开工前 30 分钟一次性配好）

| 项 | 配置 |
|---|---|
| 主分支 | `main`（唯一长期分支）；开启保护：禁止直推、禁止 force push、合并后自动删分支、要求 PR + 至少 1 个 approval、要求"对话已解决"、要求分支为最新（可开 merge queue） |
| 合并方式 | 仅启用 **Squash merging**（保持 main 线性，一 PR 一提交）；关闭 merge commit 与 rebase merge（避免混乱） |
| Labels | `route:a` `route:b` `route:c` `type:feat` `type:fix` `type:docs` `type:chore` `type:contract` `area:gameplay` `area:render` `area:world` `area:level` `area:ui` `area:map` `area:audio` `area:docs` `blocked` `needs-review` `handoff` |
| Milestones | `CP0 契约与脚手架` / `CP1 骨架可见` / `CP2 M8 可达` / `CP3 M9-M10 主流程` / `CP4 M11-M13 收口` |
| 看板 | GitHub Project：`Backlog → Ready → In Progress → In Review → Done`（列按路线泳道 A/B/C） |
| CODEOWNERS | 建议加 `.github/CODEOWNERS`（把 §4.2 的路径映射到三人 GitHub 账号；**把占位账号换成真实 handle 后再启用**） |
| 模板 | 已在仓库提供 `.github/pull_request_template.md` 与 `.github/ISSUE_TEMPLATE/task.md` |
| CI | **可选 P2**：GitHub Actions `windows-latest` 跑 `build.ps1 -Configuration Release`；当前不阻塞（验收靠本地构建日志 + 截图，PR 里贴证据） |

### 5.2 议题拆分规则

- **1 个 issue = 1 个可验收增量**，建议 ≤ 3~5 个工作日；超过就拆（`A-05a 船基础运动` / `A-05b 搁浅与靠岸`）；依赖用 GitHub 的 "blocked by" 或 issue 正文写明 `Depends on #NN`。
- 每个 issue 必填（模板已含）：**目标 / 范围外 / 交付物 / 验收标准 / 依赖 / 触碰契约或共享文件 / 需要谁配合 / 预计 CP**。
- 议题总表（创建时照抄标题与本表编号；正文把对应路线小节 + 验收标准贴进去）：

| 路线 | 议题编号 | 目标里程碑 | CP |
|---|---|---|---|
| A | A-01 ~ A-09（9 条） | M8、M9；M10/M11/M12 引擎侧 | CP0 1 条 / CP1 2 条 / CP2 1 条 / CP3 3 条 / CP1~4 1 条 / 每 CP 回归 1 条 |
| B | B-01 ~ B-08（8 条） | M10、M11 | CP0 1 条 / CP1 2 条 / CP2 2 条 / CP3 2 条 / CP3~4 1 条 |
| C | C-01 ~ C-07（7 条） | M12、M13 | CP0 1 条 / CP1 1 条 / CP2 2 条 / CP3 1 条 / CP4 2 条 |

- 每个 CP 前设一个 **集成 issue（A-09 的子任务）**：列出本 CP 应关闭的 issue 清单、合入顺序、验收步骤，作为 CP 的"收口单"。

### 5.3 分支与提交命名

- 长期分支只有 `main`；功能分支从最新 `main` 切出，命名：

```
feat/a-04-player-controller        # <type>/<路线小写>-<issue 编号>-<短横线 slug>
feat/b-05-island-route
feat/c-04-seachart
fix/c-03-prompt-flicker
docs/b-08-level-guide
chore/a-09-cp2-integration
```

- 生命周期 ≤ 5 个工作日；每天 `git fetch origin && git rebase origin/main`；合并前必须 rebase 到最新 main（Squash 合并时由 GitHub 完成）。
- 提交信息：Conventional Commits，scope 用模块名：

```
feat(gameplay): add follow camera with auto-recenter
feat(world): bake island_02/03 descs and style packs
fix(ui): stop compass marker jumping when map closes
```

- 一个分支一个 issue（强相关最多 2 个），PR 标题带编号：`[A-04] feat(gameplay): 角色控制器（胶囊 + 覆盖层行走）`。

### 5.4 PR 范围与模板

- 单 PR 只做一件事；**软上限 600 行 diff**（不含 `props.siprop`、`*.ini`、截图与 `docs/`）；超过先拆或提前在 issue 里说明。
- PR 描述按 `.github/pull_request_template.md` 填：关联 issue、路线、改了什么、验收证据（构建日志 + 截图/离线预览 + 性能数值）、共享文件/契约变更、回滚方式。
- **验收证据是硬要求**：至少 1 张 1080p 实机截图（归档到 `docs/screenshots/`，命名 `M8_*` / `M9_*` …）或日志片段；改了着色器要写"已过 DXC 并同步 bin/shaders"；新增 GPU 资源要写"`F9` 重建通过"。
- 契约类改动：PR 里单独一节 `Contract change`，列出字段/签名与影响方；未拿到三方 LGTM 不合并。
- 提前开 **Draft PR** 的时机：需要别人尽早看到接口时（CP0、B-02、C-01、A-01 建议开 Draft 让另外两人校对）。

### 5.5 代码评审与合并策略

| 项 | 规则 |
|---|---|
| 谁审谁 | 自己的 PR 不能自审：**A 的 PR → B 或 C 审**（B 优先，C 兜底）；**B 的 PR → A 审**（涉及 UI 可加 C）；**C 的 PR → A 或 B 审**；任何 PR 只要碰到 `GameContract.h` / `FrameConstants.h` / `SharedTypes.h` / `Renderer.*` / `shaders/*` / `main.cpp` → **必须 A approve** |
| 评审 SLA | 24 小时内给出第一轮意见；意见分 `must / should / nit` 三级，`must` 必须解决，`nit` 可留作者自决；`changes requested` 后在同一分支追加提交；2 轮未收敛 → 10 分钟语音对齐 |
| 合并前检查 | ① 至少 1 个有效 approve（规则矩阵满足）；② 分支已 rebase 最新 main；③ 本地 `build.ps1 -Configuration Release` exit 0、无新增 warning；④ PR 模板全项已勾；⑤ 合入顺序符合 §4.6；⑥ `WORKLOG.md` 条目已写好（可随 PR 提交） |
| 合并 | **Squash and merge**；合并由作者在 approve 后执行，CP 窗口由 A 统一执行；合并后删源分支、关 issue；main 上不共享"半成品" |
| 发布标签 | 每 CP 验证完在 main 打 tag：`cp0-base` / `cp1-nav-skeleton` / `cp2-m8-walk` / `cp3-sail-summit` / `cp4-m13-demo`；最终交付另打 `v0.8` ~ `v0.13`（可选） |
| 回滚 | 用 `git revert <squash sha>` 开一个 revert PR 或直接 revert 后推送（保护规则允许管理员紧急回滚）；禁止重写 main 历史 |

### 5.6 每日 / 每周节奏

- **每日异步站会**（群里或各自 issue 评论，3 行）：昨天完成 / 今天计划 / 阻塞（tag 对方）；有阻塞当天在 issue 里 @ 对应对接人。
- **集成窗口**：每周最后一个工作日下午（或 CP 前一天）集中合入 + 跑一遍验收动作；其余时间各自保持 feature 分支绿，不要求随时可合。
- **CP 评审（15 分钟）**：按 §4.6 的"对接验收动作"过一遍，三人确认后 A 打 tag、更新 `STATUS.md`，再开下一个 CP 的 issue。
- **文档**：每次合并后 30 分钟内由合入者在 `docs/WORKLOG.md` 末尾追加一条（`[A]` / `[B]` / `[C]` 前缀）；CP 结束时 A 更新 `STATUS.md`（已完成 / 未完成 / 按键 / 已知局限）与 `PERFORMANCE.md`。

### 5.7 开工第一天 checklist

1. 建好 labels / milestones / Project 看板（§5.1）；把三人拉进仓库协作者；配置 main 保护规则。
2. 按 §5.2 建 **CP0 的 issue**（A-01、B-01 前半、C-01 壳，加一个 CP0 集成单），各自认领；其余 issue 先建好挂在 Backlog（可按 §5.2 编号批量建，正文引用本文小节）。
3. 三人各自 clone，确认 `build.ps1 -Configuration Release` 本地绿、`bin/StylizedIsland.exe` 能启动（先验证 M7 的 `F9` 与 `VRAM` 读数）。
4. 把 §4.3 的 `GameContract.h` 草案过一遍，对齐字段/阈值/坐标约定（30 分钟评审），有意见先在 issue 提，**冻结后再开工**。
5. 开 CP0 分支：`feat/a-01-gameplay-shell`、`feat/b-01-world-data`、`feat/c-01-navoverlay-shell`，先开 Draft PR 互相可见。
6. 确认 `.github/pull_request_template.md` 与 `.github/ISSUE_TEMPLATE/task.md` 生效；如要 CODEOWNERS，先把占位账号换成真实 GitHub handle。

---

## 6. 质量门（Definition of Done，所有路线通用）

- [ ] `build.ps1 -Configuration Release` exit 0、无新增 warning；新增 `.cpp/.h` 已登记 `StylizedIsland.vcxproj`（CMake 为 GLOB，自动收）。
- [ ] 改了 `.hlsl`：DXC 校验 `ps_6_5/6_0`、`vs_6_5/6_0` 通过，`bin/shaders` 同步（跑一次 `build.ps1` 自动拷）。
- [ ] 1080p 至少 1 张实机截图（PR 附归档路径）；HUD `GPU` / `VRAM` 数值写进 PR。
- [ ] 若新增/改动 GPU 资源：`F9` 重建通过，重建后 VRAM 不涨、画面/TAA 无残留。
- [ ] 静止画面不出现 TAA 微抖（相机静止时像素稳定，与 M5b 收尾时一致）。
- [ ] 无第三方依赖（仅允许 Windows SDK 自带系统库；新增链接库如 `xinput.lib` / `xaudio2.lib` / `winmm.lib` 需在 PR 与 `COLLABORATION.md` 说明）。
- [ ] `PerFrameConstants` 改动（仅 A）双端 `static_assert` 同步、`SharedTypes.h` 与 `FrameConstants.h` 字段顺序一致。
- [ ] `docs/WORKLOG.md` 末尾追加（30 分钟内）；涉及文档同步更新。
- [ ] PR 可独立 `git revert`，不依赖其他未合入分支。

## 7. 风险与回退（并行开发特有）

| 风险 | 表现 | 应对 / 回退 |
|---|---|---|
| **契约反复变** | A 改了 `NavState`，B/C 当天全红 | CP0 冻结；RFC + 三方 LGTM；只追加不改序；变更后当天 rebase；紧急时 A 直接 fix 两端编译 |
| **Renderer.cpp 成瓶颈** | 多人想改 `Frame` 接线 | CP0 预留全部 hook；B/C 只提 handoff issue；A 集中接线 |
| **`vcxproj` 冲突** | 多人同时追加源文件 | 只追加不重排；并集合并后立即本地编译；必要时把新文件统一挪到文件末尾 |
| **多岛生成卡顿 / 显存涨** | 切岛 > 1.5 s、VRAM 逐岛上涨 | B 只保当前岛 CPU 数据可选缓存；A 只保留当前岛 GPU；`Terrain::Generate` 实测耗时写进 PERF；若 > 1.5 s 加加载提示（C 出 `LOADING...` 文本）并降低种子/分辨率 |
| **TAA 运动拖影** | 角色/船移动时 1~2 帧残影 | 先靠 3×3 clamp；明显时对动态像素降历史权重（24 px 规则已有）或在角色/船邻域用 `taaParams` 降权；必要时 `--no-taa` 对比定位 |
| **A 路线吃紧**（它同时含 M8+M9） | CP2/CP3 滑期 | 先保 M8（角色 + 相机）→ M9 船可简化（转向/侧倾可后补）；B-03、A-08 由我兜底；C 的迷雾/图钉可延到 CP4 |
| **B 路线新风格耗时** | 3 套风格只有 2 套好看 | 第三套降级为"换色板 + 换植被密度 + 少量道具"的同结构岛；关卡机关从 4 种降到 3 种 |
| **文件冲突/返工** | PR 冲突频繁 | 缩短分支寿命、减小 PR；CP 前 1 天冻结非必要改动；冲突由合入者按 §4.7 处理并记录在 issue |
| **排期与课业冲突** | 某些周不可投入 | 以 CP 为最小交付单位（每个 CP 都可单独演示）；任何 CP 可压缩为 2~3 天，先保"可演示闭环"再补内容 |

## 8. 关联文档

- 玩法总体设计：[PLAN.md](PLAN.md) §9（体验支柱 / M8~M13 / 技术预留 / 风险）
- 交接速览：[STATUS.md](STATUS.md)
- 协作与编码规范（Pass 布局、常量偏移、根签名、设备丢失）：[COLLABORATION.md](COLLABORATION.md)
- 性能预算与演练清单：[PERFORMANCE.md](PERFORMANCE.md)
- 逐轮记录与踩坑（各路线追加自己的条目）：[WORKLOG.md](WORKLOG.md)
