# 合并后检查与后续计划（NEXT_PLAN）

> 检查时间：2026-12-25 17:40（`main` 已合并 PR #1 路线 C、#3 路线 B / En-B、#4 路线 A）
> **已被 `docs/ROADMAP_V2.md` 接续（2026-12-27）**：后续以第一关可玩化 + 赛璐璐阴影方向为主，本文件的 P0/P1 问题清单仍有效，S0~S3 已映射到 ROADMAP_V2 的 P0~P5（见其 §七）。
> 关联：`docs/WORKSTREAMS.md`（路线与 CP 定义）、`docs/STATUS.md`（进度表，**落后于现状，见 N-15**）、`docs/COLLABORATION.md`、`docs/DEMO_SCRIPT.md`、`docs/PERFORMANCE.md`

---

## 一、现状核对（事实）

| 项 | 结论 |
|---|---|
| 分支 / 历史 | 当前 `main`：`84b11f5`（Merge PR #4 路线 A）← `320deae`（PR #3 路线 B）← `cd22bfd`（PR #1 路线 C）；工作区干净，共 214 个跟踪文件 |
| 构建 | `build.ps1 -Configuration Release` **exit 0**；1 个 warning：`C4244` 来自 `src/world/MapBaker.cpp(317)`（`std::wstring` → `std::string` 隐式构造） |
| 路线 C（导航/界面） | 已合入：`NavOverlay.*`、`UiText.h`、`BitmapFont` 中文点阵、`Audio.*`、`NavMap.hlsl`，`--demo-ui` 假数据可跑（11:18/11:41 实机截图在 `docs/screenshots/`） |
| 路线 A（操控/相机/船） | 已合入：`GameSession` / `GameInput` / `PlayerController` / `BoatController`、`Camera` Follow 模式、hero 占位网格、`WaterPass` 船尾尾迹（b1 `WakeConstants`） |
| 路线 B（世界数据） | 已合入：`src/world/{IniDoc,IslandDesc,MapBaker,StylePack,WorldRuntime,Interactable}.*`、`assets/islands/island_01.ini`、`island_02.ini`、`assets/props.siprop`、`docs/ASSETS.md`、`tools/bake_props.py` |
| 已闭环 | ① A 内部：输入 → 角色/船/相机（OnFoot / Sailing / Transition）；② C 内部：`--demo-ui` 假位姿/假事件 → 全部导航 UI；③ B 内部：`--dump-world --island N --verify-route` 离线数据与海图自检 |
| **未闭环** | **B → A**：`WorldRuntime` 只在 `main.cpp` 的 `--dump-world` 分支使用，**游戏运行时没有加载任何岛数据 / 交互物 / 世界事件 / 海图 / 多岛**（`Renderer.h:86` 仍是注释占位 `WorldRuntime* m_world = null;`）。**A → C**：`GameSession::Nav()` 只填了 `player/boat/onBoat/canLand/mapOpen/activeIsland`，`Renderer` 没有读它；`m_navState` 仅由 `--demo-ui` 的 `AdvanceDemo` 填假数据 |

> 一句话：三条路线各自已完成，**缺的是「A 的运行时 ↔ B 的数据层」与「A 的 GameSession ↔ C 的导航层」两座桥**；合并后当前可玩状态是「真实角色/船/相机 + 可选假数据 UI」。

---

## 二、问题清单（按优先级）

### P0 —— 合并后主体验不可用 / 错乱

| 编号 | 问题 | 证据 |
|---|---|---|
| **P0-1** | **真实游戏没有任何导航 UI**：`m_demoUi` 为 false 时 `NavOverlay` 的输入、渲染、光标释放全部不执行。根目录 `一键启动StylizedIsland.bat` 默认仍带 `--demo-ui` → 画面是真实 `GameSession` 控制的第一/第三人称，**UI 却是假位姿（绕圈）+ 假事件**，罗盘读数与玩家实际位置无关 | `Renderer.cpp:366-371`（demo 输入）、`:671-683`（demo 渲染）、`:800-802`；根 bat `DEMO=1` |
| **P0-2** | **真实模式按 `M` 会「假死」**：`GameSession::m_mapOpen` 置位后冻结角色/船操控（`GameSession.cpp:83`），但 `Renderer` 不看它 → 无地图、相机仍可动、鼠标仍被捕获；`HandleBack()` 只看 `m_navState.mapOpen`（恒 false）→ 按 `Esc` 直接退出。**两套 `mapOpen` 状态机未统一** | `GameSession.cpp:60-71, 83`；`Renderer.cpp:435, 808-814`；`Renderer.h:121` |
| **P0-3** | **世界层（B）未接运行时**：游戏里没有交互物（石灯/可击碎岩石/可推石块）、没有 `WorldEvent`（收集/登顶/存档/目标/发现）、没有 `IslandMapData`（`NavState.map == nullptr`，海图只能画占位）、没有多岛加载。M10「海→山通关关卡」实质未落 | `main.cpp:77-129`（只有 `--dump-world` 用 `WorldRuntime`）；`Renderer.cpp` 无 `WorldRuntime` 引用；`GameSession.cpp:17` `m_nav.map = nullptr` |

### P1 —— 一致性 / 功能未完成

| 编号 | 问题 | 证据 / 说明 |
|---|---|---|
| **P1-1** | **交互键 `F` 与提示 `[E]` 不一致**：`GameInput.cpp:27` 交互用 `F`（注释：E 被 Orbit 相机 QE 平移占用），但界面提示写死 `[E] `，玩家按 E 无反应 | `GameInput.cpp:27`；`UiText.h:59`；A 的 WORKLOG 也记了「E 键文案（实际 F）待统一」 |
| **P1-2** | **HUD 按键提示过期**：只有 Orbit 相机与画质开关，缺 `C`（切相机）/ `F`（交互/上下船）/ `M`（海图）/ `R`（重置场景）/ `Shift`（冲刺）；`镜头 : 距离/偏航/俯仰` 读数在 Follow 模式下对玩家含义不清 | `UiText.h:27-30`；`README.md:108` |
| **P1-3** | **启动开关解析了但未接线**：`--island=N` / `--style=N` / `--start=boat` / `--demo-nav` 只在 `main.cpp` 解析并打印，`GameSession::SetActiveIsland/SetStyleIndex/SetStartOnBoat/SetDemoNav` 无任何调用方；`--island=N` 仅对 `--dump-world` 生效 | `main.cpp:20-47, 143`；`GameSession.h:43-47`（grep 无调用） |
| **P1-4** | **`viewYaw` 语义要按实际相机取值**：契约注释写「步行=相机 yaw，航行=船 yaw」，而 `Camera::Yaw()` 是轨道角（Follow 模式下另有 `m_followYaw`）。接线时步行请用 `YawFromDir(cam.Forward().x, cam.Forward().z)`（`Forward()` 由 `target-eye` 算出，是真实视线），航行用 `BoatController` 的 heading | `GameContract.h:104`；`Camera.cpp:198-204` |
| **P1-5** | **收集进度无契约字段**：C 目前由 `Collected` 事件 `param` 自计（`param ≥ 1` = 总数）。真实收集物接入后事件若丢/乱序会漂；建议 A 在 `NavState` 追加 `collectedMask / collectedCount`（RFC），或明确 `Collected.param` 永远带总数并由 A 每帧写 `NavState` | `NavOverlay.cpp` `QueueEvents`；`STATUS.md` 收集进度说明 |
| **P1-6** | **多岛内容不足**：`assets/islands/` 只有 `island_01.ini`、`island_02.ini`；`UiText` 已有第 3 岛名（雪泉之岛）与未知岛占位。M11 要求 ≥3 种地域风格、多岛切换，均未做 | `ls assets/islands`；`WORKSTREAMS.md` M11 |
| **P1-7** | **通关链闭环缺运行时**：B 的交互物前置/解锁、灯塔点亮、石块推动、登顶判定都在 ini/离线校验里；游戏里既没有物体也没有判定，目标（`objectiveX/Z`）无数据来源 | `island_01.ini`；`WorldRuntime.cpp` 仅离线 |
| **P1-8** | **两个启动脚本重复**：根 `一键启动StylizedIsland.bat`（默认 `--demo-ui`，注释「M7 baseline」已过期）与 `StylizedIsland/StylizedIsland.bat`（A，默认真实模式，注释写「E toggle boat」实际 F），默认行为相反 | 两个 bat |

### P2 —— 清理 / 质量 / 文档

| 编号 | 问题 | 说明 |
|---|---|---|
| **P2-1** | `tools/` 残留合并临时文件且已入库：`main_GameContract.h`、`main_STATUS.md`、`main_WORKLOG.md`、`merged_STATUS.md`、`merged_WORKLOG.md`、`merge_status.py`、`restore_siprop.py`、`dump_conflict_files.py`、`inspect_merge.py`、`list_tracked.py`、`__pycache__/`（`.pyc` 已跟踪）；`tools/python/` 22 MB 未入库但占盘 | 建议只保留 `bake_props.py`、`bmp2png.py`（以及要留的工具，需在 README/ASSETS 说明） |
| **P2-2** | 编译 warning `C4244`：`MapBaker.cpp(317)` 宽字符转 `char` | 改 `WideToUtf8` 或 `std::string(w.begin(), w.end())` 前先转窄 |
| **P2-3** | `STATUS.md` 停在 11:25（C 视角）：仍写「A/B 路线未开工」「路线 C 尚未开工」，**没有路线 A/B 表**，M8~M13 仍 `⬜`；`README.md` 按键表 / 架构 / 启动说明未含 A/B；`COLLABORATION.md` 未提 `WakeConstants`（b1）、hero 网格、`GameSession` 接线；`PERFORMANCE.md` 未含 A 之后复测；`DEMO_SCRIPT.md` 以 `--demo-ui` 为主，完整流程仍写「待 A/B 合入」 | N-15 统一 |
| **P2-4** | 函数内 `static` 变量：`GameSession.cpp:87` `s_rejectCooldown`、`Renderer.cpp:428` `s_prevMode`（跨实例共享，重置/多窗口会串） | 改成员变量 |
| **P2-5** | C 遗留小事：补拍 4 张实机截图（`C_demo_compass_banner` / `C_demo_chart` / `C_demo_summit` / `C_demo_720p`）；`DEMO_SCRIPT.md` §4 性能数据回填 | 见 `DEMO_SCRIPT.md` 截图表 |
| **P2-6** | 沙箱无法运行 exe（`--dump-world` 也 exit 5），离线校验结果需在本机复跑存档 | 本机跑 `bin\StylizedIsland.exe --dump-world --island 1 --verify-route` 看 `island.log` |

---

## 三、后续计划（建议 4 个阶段，共约 8~10 天）

> 原则：**先止血（让真实模式可玩、不假死），再搭桥（B→A、A→C），最后收口（内容/多岛/文档/性能）**。
> 负责建议：A = 操控/相机/集成 owner；B = 世界数据/关卡；C = 导航界面/音频/演示文档。

### 阶段 S0：合并后止血与一致性（第 1 天，C 可主导大部分）

| 任务 | 内容 | 涉及文件 | 负责 | 验收 |
|---|---|---|---|---|
| **N-01** | 统一 `mapOpen` 状态机：`Renderer` 每帧以 `m_gameSession.MapOpen()` 为准写 `m_navState.mapOpen`；`HandleBack()` / `WantsFreeCursor()` 读同一来源；`GameSession::Update` 的 `Esc` 返回值与 main 的 `HandleBack` 归一为一条路径 | `Renderer.cpp:359-377, 435, 808-814`、`Renderer.h:121`、`GameSession.cpp:60-71`、`main.cpp:170` | C + A 评审 | 真实模式按 M 开关不冻结；开图时鼠标释放、Esc 先关图再退出 |
| **N-02** | 叠层去门控：`NavOverlay::Build/Render` 改为始终执行（真实模式用真实 `NavState`；`--demo-ui` 仅作为数据源开关，不再控制是否渲染） | `Renderer.cpp:366-371, 671-683`、`Renderer.h:107-114` | C | 不带 `--demo-ui` 能看到罗盘/提示/横幅（数据随后由 S2 填真） |
| **N-03** | 默认启动切真实模式：根 `一键启动StylizedIsland.bat` 改为默认无 `--demo-ui`（`/demo` 才带）；删除或合并 `StylizedIsland/StylizedIsland.bat`（保留一个入口，注释更正） | 两个 bat、`README.md` | C | 双击根 bat 进入真实游戏（Follow 相机 + 真实操控） |
| **N-04** | 键位与文案统一：交互键二选一（建议 Follow 模式用 `E`、Orbit 才用 QE 平移；若保留 `F` 则提示改 `[F]` 并同步 `DEMO_SCRIPT`）；HUD 按键行补 `C / F(或 E) / M / R / Shift`；`HudCam` 行在 Follow 模式可显示当前模式 | `GameInput.cpp:27`、`UiText.h:27-30, 59`、`NavOverlay.cpp PromptLabel`、`Renderer.cpp ComposeHudData` | C + A 决定 | 提示键名与实际按键一致；HUD 行覆盖全部当前按键 |
| **N-05** | 清理：删 `tools/` 临时快照与合并脚本（P2-1）；修 `MapBaker.cpp:317` warning；`static` 局部改成员（P2-4） | `tools/`、`MapBaker.cpp`、`GameSession.cpp`、`Renderer.cpp` | A/B | Release 0 warning；`git ls-files StylizedIsland/tools` 只剩正式工具 |

**S0 出口**：根 bat 启动 = 真实游戏；`M` / `Esc` 行为一致无假死；构建干净；仓库无临时文件。

### 阶段 S1：世界运行时接线（B → A，第 2~4 天，A 主导，B 协助）

| 任务 | 内容 | 涉及文件 | 负责 | 验收 |
|---|---|---|---|---|
| **N-06** | `Renderer` / `GameSession` 持有 `WorldRuntime`：启动按 `--island=N` 加载 ini → 生成对应 seed 地形 → `BuildIslandCpu`；把 `activeIsland/styleIndex/startOnBoat` 真正注入 `GameSession`（P1-3） | `Renderer.h/.cpp`（`m_world` 占位转正）、`GameSession.cpp Init`、`main.cpp` | A | 启动日志出现岛 id/seed；`--island=2` 实机换成第二座岛地形 |
| **N-07** | 角色/船表面查询接 `WorldRuntime::QuerySurface`（桥/台阶/栈道覆盖层、挡墙、可下船点）；交互物（Light/Break/Push）进场景渲染并可用交互键触发（含前置/解锁链） | `PlayerController.cpp`、`BoatController.cpp`、`Props`/`PropPass` 或新运行时绘制、`WorldRuntime` | A + B | 角色能走上栈道/木桥；按交互键点亮石灯、击碎岩石、推动石块（日志 + 画面变化） |
| **N-08** | 世界事件转交：`WorldRuntime::Events` → 每帧 `m_navEvents`（`WorldEvent`）+ `m_audio.PlayEvent`；目标/收集/登顶/存档/发现事件由真实玩法产生；`NavState.objective*` 由目标系统写 | `WorldRuntime.h/.cpp`、`Renderer.cpp:373-377`、`GameSession.cpp` 同步段 | A | 实机触发：横幅「石灯已点亮 / 收集 n / 8 / 登顶成功 / 已存档 / 目标已更新」+ 对应占位音 |
| **N-09** | 海图数据：`MapBaker` 的 `IslandMapData`（baseRGBA / fog / landmarks）交给 `NavState.map`；迷雾随玩家行进由 `WorldRuntime` 揭示；切岛时重建 | `WorldRuntime`、`GameSession.cpp:107-118`、`Renderer` | A + C | `NavState.map` 非空，海图不再显示「占位」；迷雾随走动变亮；地标 discovered 随靠近变更 |

**S1 出口**：真实游戏里「走 → 交互 → 事件 → 音频/横幅（横幅在 S2 接真，但事件已进 `m_navEvents`）→ 船 → 下船 → 登顶」全链路可走；`--dump-world --island 1/2 --verify-route` 仍 PASS。

### 阶段 S2：导航 UI 接真实数据（A → C，第 4~6 天，C 主导，A 配合）

| 任务 | 内容 | 涉及文件 | 负责 | 验收 |
|---|---|---|---|---|
| **N-10** | `GameSession` 填全 `NavState`：`viewYaw`（Follow 用 `YawFromDir(cam.Forward().x, cam.Forward().z)`，航行可用船 heading）、`hasPrompt/promptKey`（`InteractInfo.promptKey` + `BOARD/LAND`）、`showCompass`、`objectiveIsland/objectiveX/Z`、`map`、`canBoard/canLand` | `GameSession.cpp:107-118`、`Renderer.cpp` 相机段 | A（字段）+ C（消费确认） | 罗盘航向与视线/船头一致；屏外箭头方向正确 |
| **N-11** | `NavOverlay` 适配真实数据：`map/fog/landmarks` 来自 B（已由 N-09 给）；收集进度改读 `collectedMask/Count`（若 A 按 P1-5 追加 RFC）或保留 `Collected.param` 约定；切岛重置；`--demo-ui` 保留为纯演示数据源 | `NavOverlay.cpp`、`GameContract.h`（RFC）、`UiText.h` | C | 真实海图 + 真实图钉 + 真实进度；切岛后重置 |
| **N-12** | 真实数据下复测全部界面：罗盘 / `[E]` 或 `[F]` 提示 / 横幅 / 屏外箭头 / M 海图（缩放、放钉、删钉、平移）/ 音频；按真实流程走一遍 `DEMO_SCRIPT` 三分钟版 | `DEMO_SCRIPT.md`、`docs/screenshots/` | C | 6 张实机截图齐；`DEMO_SCRIPT` 完整流程步骤与实测一致 |

**S2 出口**：**不带 `--demo-ui` 的完整游戏**界面全部真实；`--demo-ui` 只作为回归/演示模式保留。

### 阶段 S3：内容、多岛与收口（第 6~9 天，全员）

| 任务 | 内容 | 负责 | 验收 |
|---|---|---|---|
| **N-13** | 多岛与风格包：`island_03.ini`（雪泉/火山等 ≥3 风格）、切岛流程（船靠岸→发现→加载新岛→海图/地标/迷雾重建）、`--style=N` 生效 | B + A | 实机可切换 ≥2 座岛且画面/海图均正确 |
| **N-14** | 岛 1 通关关卡闭环：石灯点亮 → 木桥修复 → 石块推动 → 登顶（环绕镜头/光柱/地图地标点亮）；目标推进与完成反馈 | A + B + C | 从出生点按 `DEMO_SCRIPT` 走通 10~15 分钟流程 |
| **N-15** | 文档统一：`STATUS.md` 补路线 A/B 表与 M8~M13 状态、更新时间线；`README.md` 按键/启动/架构/实测数据；`COLLABORATION.md` 补 `WakeConstants`(b1)、hero 网格、`GameSession` 接线顺序、真实数据流；`PERFORMANCE.md` 复测；`DEMO_SCRIPT.md` 按真实流程改写 + §4 数据；`WORKLOG.md` 续记；`GameContract.h` 若加字段做三方 LGTM 并打 tag | A + C | 接手读一遍文档能跑通、能改 |
| **N-16** | 质量门：Release 0 warning；`--dump-world --island 1/2/3 --verify-route` PASS 存档；`--test-device-lost` / F9 回归；性能预算回归；PR 收口 | A | 全部打勾，合入 main |

---

## 四、决策点（需三人确认后再动）

1. **交互键**：`E`（Follow 模式用 E、Orbit 保留 QE）还是 `F`（界面提示全部改 `[F]`）？——影响 `GameInput.cpp`、`UiText.h`、`DEMO_SCRIPT`。
2. **`--demo-ui` 去留**：建议保留为「演示/回归数据源」但**不默认**；根 bat 默认真实模式。
3. **收集进度契约**：真实收集物接入后，是否在 `NavState` 追加 `collectedMask / collectedCount`（RFC，三方 LGTM）；若不追加，A 必须保证 `Collected.param` 每事件带总数。
4. **默认相机模式**：启动默认 Orbit 还是 Follow？（A 目前启动默认 Orbit，`C` 键切换；真实游戏建议默认 Follow。）
5. **多岛规模**：CP4 前做 2 岛还是 3 岛（M11 要求 ≥3 风格，时间紧可先 2 岛 + 1 风格包变体）。

---

## 五、风险

- **S1 是最大工作量**（世界运行时接线跨 A/B 两人、涉及地形/道具/交互/事件/海图），若拖期可先保「岛 1 + 交互物 3 类 + 海图」，把多岛/第 3 风格推到 S3。
- `NavOverlay` 目前没有真实数据路径，N-02 先让它「空数据也能画」（`map == nullptr` 已有占位、`showCompass` 默认 false 时可不画），避免 S0 变成大片空白。
- 真实事件接入后 C 的自计收集进度（P1-5）要复核；`Collected.param` 语义已在 `STATUS.md` 写明，A 照做即可。
- 本机归档：`tools/python/` 22 MB 不入库，清理 `tools/` 临时文件时注意别删 `bake_props.py` / `bmp2png.py`。
