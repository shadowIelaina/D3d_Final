# 项目进度交接（StylizedIsland / 风之屿）

> 给组员看的速览：现在做到哪、哪些已完成、哪些没做、怎么跑起来、已知问题。
> 详细内容见 [README.md](../../README.md)（总览与实机数据）、[docs/PLAN.md](PLAN.md)（技术方案 + §9 玩法路线）、[docs/WORKLOG.md](WORKLOG.md)（逐轮记录与踩坑）、**[docs/ROADMAP_V2.md](ROADMAP_V2.md)（2026-12-27 起的新计划：第一关可玩化 + 赛璐璐阴影方向）**、**[docs/PLAN_HERO.md](PLAN_HERO.md)（主角换 KayKit Knight 的模型/动画接入详案，阶段 P1.5；✅ 已按 H-01~H-09 全部落地）**、[docs/COLLABORATION.md](COLLABORATION.md)（接手必读：Pass 布局 / 常量偏移 / 根签名）、[docs/PERFORMANCE.md](PERFORMANCE.md)（M7 性能预算 / 显存 / 设备丢失演练）、**[docs/WORKSTREAMS.md](WORKSTREAMS.md)（M8+ 三条并行工作路线 A/B/C、接口契约与 GitHub 协作规范）**。

> **维护要求**：任何提交 / 合并（代码、着色器、资产、计划、文档）都必须同步更新根目录 **`README.md` §1「当前状态」表 + 文首「最后更新」行**，并在本文件与 `docs/WORKLOG.md` 留下记录；提 PR 按 `COLLABORATION.md` §7 自检清单逐条勾选，状态没同步不合入。

最后更新：2026-12-30 18:50（**第一关关卡地图重整（只改 `assets/islands/island_01.ini` 数据）**：① **推石块 `(20,-50)` → `(-25,14)`**——原位置在岛东侧开阔坡上，距 spawn→山顶主路径最近点约 **60 m**、距岩石隘口 **162 m**，玩家必须横穿整座岛推 6 m 再折返，且推完不改变任何空间关系；新位置贴主路径 2 m、正在「西脊爬完 → 转向鸟居」的拐弯上，槽位 `(-22.2, 8.6)` 沿参道方向（行程 6.08 m ≈ 4 档，h=37.72，沿途陆地 100%），推块自此是「岩石隘口（破坏门）→ 西脊爬升 → 推块（推动门）→ 鸟居」的**第三道门**；② **8 个收集点重排**——原来 8 点全排在岛东侧一条弧上（x −24…64），主线 90 m 爬升里一个都没有，最后两跳还要 59 m / 74 m 跨岛折返；现在 01~05 沿主路径两侧 4~9 m 均匀铺开（段距 5/27/34/31/22 m），06 放到东侧「水井」地标旁、07 放到北岸「木桥」地标前（两个原本只是海图图钉的地标终于有实际去处），08「海图碎片」放到鸟居前参道尽头作登顶前最后一件奖励；顺带解决「collect.07 距推块 5.7 m、距槽位 7.4 m 互相抢注意力」。验证：Release **0 warning / 0 error**；`--dump-world --island 1/2 --verify-route` **双 PASS**（8/8 收集链、每段陆地 100%、可达格 13097/13109、岩石隘口仍 1.0 m 堵死）；`--flow-sim --island 1/2` / `--hero-check` / `--anim-sim` / `--audio-check` 全 PASS；整帧 GPU **1.993 ms**（改前 1.976，噪声内）。见三·三十一。）此前 2026-12-29 17:4x（**P3 V-22 PCSS 真半影完成（改动留在工作区）**：`SampleCascade` 第 3 段加 8 方向 blocker search，按「接收面到遮挡体的光向距离 × `SI_PCSS_LIGHT_SIZE(0.16)`」定半影宽度并 clamp 到 `[0.75, 4]` 纹素，贴地遮挡硬、悬空遮挡软；`SI_PCSS_SEARCH_SCALE=0` 可回退 V-20。整帧 1.965 → **1.976 ms**。证据图 `docs/screenshots/V22_pcss_before_after.png`。见三·三十。）此前 2026-12-29 17:15（**P2 最后一项 V-18 关卡数据收口完成（改动留在工作区）**：① `--verify-route` 新增 **2 m 网格走路可达性**——地形按 `QuerySurface` 口径（`h ≥ 0.2 m` 且 `walkable`）栅格化 192×192、8 邻接 BFS，硬校验 **山顶 / 3 个交互物 / 8 个收集点 / 推块槽位 / 上船点** 都从出生点走得到（旧校验只按「直线每 10 m 抽样陆地覆盖 ≥ 50%」，绕不开悬崖与深水）；② 新增**岩石「堵路」校验**——岩石必须落在 spawn→山顶 BFS 最短路 **3 m 内**（否则 FAIL），再量岩石处可走走廊宽度（≤ 岩石+玩家直径 2.6 m = 堵死隘口，更宽只 WARN），并打印主路径最窄三处候选；③ **数据修正**：岛 1 岩石 `(30,60)` → **`(-27,105)`**（原位置距主路径 **57 m**，玩家不碰它也能上山，等于没挡路；新位置走廊 **1.0 m**，堵死隘口），岛 2 岩石 `(-60,40)` → `(-65,53)`（该岛主路径最窄 14 m、无隘口，如实 WARN）；④ **清体验债①：推块时玩家跟随**——新增 `PlayerController::Nudge`（复用「可站 + 台阶 ≤ `kStepHeight` + 不撞交互物」行走规则），`GameSession` 在推块缓动前后各取一次石块位置，把**同帧位移补给玩家**（只在玩家距石块 ≤ `kInteractRadius + 0.5` 且在推动轴后方 `cos ≥ 0.5` 时生效）；⑤ **清体验债②：上船点断言**——出生点保持 `(-22,143)`（V-19 取景），改为断言「码头 `kBoardRadius` 2.6 m 内存在走得到且水深 ≤ `kFallDepthIn` 0.65 m 的格子」，实测上船点 `(-23,149)` 距船 2.51 m、水深 -0.61 m（干脚），走 8.3 m 浅滩即到；⑥ 交互物碰撞半径 `0.55/0.95/0.70` 去硬编码（`kLanternBlockRadius/kRockBlockRadius/kBlockBlockRadius`）。验证：Release **0 warning / 0 error**；`--dump-world --island 1/2 --verify-route` **双 PASS**；`--flow-sim --island 1` / `--hero-check` / `--anim-sim` PASS；推块跟随用临时数据 + 注入 `E`×4 实测 4 档连贯进槽、玩家跟随 2.5 m（临时改动与脚本已还原）；整帧 GPU **1.951 ms**（改前 1.948，噪声内）。见三·二十五。）此前 14:10（**P4 氛围第一步 V-28 石灯克制点光 + V-29 太阳时段随流程推进完成（改动留在工作区）**：① **V-28**：`PerFrameConstants` **672 → 704 B**（`pointLightPosRadius` / `pointLightColorIntensity`，双端 `static_assert`），`StylizedLighting.hlsl` 新增 `LanternFill`——石灯点亮后只有 **1 盏**低强度暖光（半径 6 m、强度 1.0、色 `(1.0,0.66,0.32)`），**只做加性环境染色**（不查 Ramp 色阶、不另算阴影、wrap 半兰伯特无第二道明暗交界）→ 不切碎硬边色阶（文章「多光源打架」坑）；未点亮时强度 0、着色器整段跳过；`StylizedShade` 因此多一个 `worldPos` 参数（Terrain / Prop / Vegetation / Debris 四个调用点同步），自发光网格（灯罩）用可选参数 `pointFill = 0` 退出补光不过曝。② **V-29**：新增 `SunTimeForStage` 表 + `Renderer::UpdateSunStage`（指数缓动 τ=1.15 s）——Intro/ToLantern 上午 `0.74/0.72` → ToRock `0.66/0.80` → ToBlock `0.58/0.88` → ToSummit `0.50/0.96` → **Cleared/Epilogue 黄金时刻 `0.40/1.06`**，色温 / 天空色板 / 雾 / 阴影方向全部由既有 `RecomputeSun` 自动跟随；V-19 重开阶段回 Intro → 太阳随开场缓回清晨。验证：Release **0 warning / 0 error**；`--flow-sim` / `--dump-world --verify-route` 两岛 PASS；`--hero-check` / `--anim-sim` PASS；实机「走到石灯按 `E`」截图确认纸窗发光 + 灯脚一圈暖色光池（放大后衰减平滑、无硬边圆环、灯罩未过曝）；黄金时刻 A/B 同取景均值 **R 123→117 / G 142→120 / B 94→60**（明显转暖），整帧 GPU **2.05~2.13 ms**。见三·二十二。）此前 02:30（**P1.5 主角换 KayKit Knight 完成（H-01~H-09，改动留在工作区）**：`tools/bake_hero.py` 离线把 `Knight.glb`（41 骨 / 6 蒙皮件 / 4 刚体挂件）烘成 `assets/hero.sihero`（**15.97 MB / 5227 顶点 / 5432 三角 / 88 帧 / 6 段 @12 fps 逐帧顶点动画**）——烘焙期完成 LBS 蒙皮、`x=-x` 转左手系并翻绕序、调色板贴图最近邻取色写进顶点色、按 Idle 第 0 帧归一化到 1.60 m、每帧算一份描边用平滑法线；运行时只走**根 SRV t3** 的 `StructuredBuffer` 查表（`gHeroAnim[(f*3+k)*5227+vid]`，两次查表 + 一次插值，零骨骼零矩阵数组）。引擎侧：`RootSignatureBuilder::AddRootSrv`、`Props::LoadHero`（格式/长度/顶点数/帧数全校验，缺失时保留程序化兜底）、`PropMeshInfo::heroAnim` 标记 + **3 套 Hero PSO**（主通道 `VSMainHero` / 描边 `VSOutlineHero` / 阴影 `VSMainHero`，输入布局与根签名对其它 Pass 零改动）、`PerFrameConstants` **640 → 672 B**（`heroAnim0/1`，双端 `static_assert`）、`gameplay/HeroAnim` 状态机（Idle/Walk/Run 按速度选段 + 0.12 s 交叉淡入 + 一次性动作 0.08/0.12 s 混入混出）、F1 面板新增「角色 : 动画 …」读数。**踩坑**：一开始把动画标记塞进共享 `VSInput`（`INSTANIM`），导致复用同一 `VSMain` 的 `CollectiblePass` 启动时 `CreateGraphicsPipelineState E_INVALIDARG` 致命退出；改为「共享入口一行不动 + 主角单独入口/PSO」后恢复。验证：`--hero-check` PASS（6 段表与 `HeroAnim.h` 完全对齐）、`--anim-sim` 全部断言 PASS（Idle/Walk/Run 帧区间、Chop/Interact/Cheer 触发与自动混出、驾船隐藏、帧号不越界）、Release **0 warning / 0 error**、`--bench --bench-view=0` 固定机位实机截图确认骑士完整出图（盔甲/红宝石/右手剑/左手盾/墨线/接触阴影正常，脚底贴地）、`island.log` 无 ERROR。显存 +15.79 MB。**用户实机复测通过（2026-12-29 02:40）**——待机 / 走 / 跑 / 交互全部正常，本次工作收口。见三·二十一。）此前 23:05（**P3 V-27 阴影 bias/法线偏移按纹素世界尺寸重推 + O/B/N/T 全组合性能回归**：整帧 1.497~1.757 ms，详见三·二十）→ 21:55（**P3 V-25 水面接收阴影完成（未提交，改动留在工作区）**：`Water.hlsl` 直接复用 `StylizedLighting.hlsl` 的 `SampleShadow`（V-20 软阴影 + V-21 级联混合同一套），采样点取水面交点抬 2 cm、法线固定 up（bias/normalOffset 不随波浪动画抖动）；太阳高光乘 `shadowVis`，水体/泡沫/格网/反射在混合后统一乘 `lerp(1, 冷调, (1-shadowVis)×0.75)`，**`alpha` 与反射/透明混合链一行未改**；`WaterPass` 根签名只补 **`s1` 比较采样器**（阴影数组 `t2` 本就在共用的 4 张 SRV 表里，`lightViewProj/shadowParams/cascadeSplits` 本就在 `b0`），未新增描述符槽、未动 `PerFrameConstants`（仍 624 B）。路线 A 的 `b1` 航迹常量 / `waterFx` / 水深分层 / 泡沫 / 反射算法与根参数编号全部未改，仅航迹泡沫在影内跟水体一起冷调压暗。实测整帧 **1.49~2.19 ms**（船上视角 1.52 ms、水面 0.37 ms；俯视水面整帧 2.08 ms、水面 0.81 ms），仍远低于 4 ms。Release 全量重建 **0 warning / 0 error**；`--flow-sim --island 1` PASS；`--dump-world --island 1 --verify-route` PASS（地标 4 个）。`GameContract.h` 零改动。见三·十九。）此前 21:40（**P3 V-23 + V-24 三级阴影色阶 + 阴影色相/交界暖色带完成（未提交，改动留在工作区）**：Ramp **行 0 从灰度三阶改成「一像素三级」**——R 亮部（原三档，逐字节不变）/ G 阴影部（CSM 影内两档转折）/ B 闭塞暗部（背光 + 被遮挡才走），参数集中在 `StylePack::CelRamp`；`StylizedShade` 的直射项仍乘连续 `shadow`（**V-20 软边 / V-21 级联混合未被量化**），环境光改「亮部一套（与原式逐字相同）、阴影侧一套（冷色相 × 分档）」按 `1-shadow` 连续插值，**完全受光区逐像素不变**；V-24：阴影色相往冷蓝紫偏 0.35（B/R +3~10%，越暗越冷）、明暗交界加 `1.10/1.02/0.92` 窄暖带（只乘直射项 → 只落在太阳侧）、Rim 在影里保留 35%（高光/Rim 只在受光侧起主导）。同机位实测：亮部（23.4% 像素）**−0.4%**、中间 −14%、阴影 −21%、暗部 −40%；整帧 **1.80 → 2.23 ms**（仍远低于 4 ms；增量几乎全记在「抗锯齿」槽，按 `T` 关 TAA 后仍有 2.21 ms，判为全屏读带宽/时钟态，留 V-27 复核），阴影 Pass 0.10 不变、地形 0.76→0.78。Release 全量重建 **0 warning / 0 error**；`--flow-sim --island 1` PASS；`--dump-world --island 1 --verify-route` PASS（地标 4 个）。未动 `WaterPass` 根签名（V-25 另行协同），`GameContract.h` 零改动。见三·十八。**）此前 21:10（**P3 V-21 级联混合 + 级联配置评估完成（未提交，改动留在工作区）**：`SampleShadow` 拆成「单级 `SampleCascade` + 选级/交界混合」，`viewDist` 落在**本级远端 12%** 区间内时与下一级按距离 lerp（带首/带尾都连续，最后一级直接返回），采样参数仍集中在 `StylizedLighting.hlsl` 顶部常量；`ShadowPass::Update` 的级联距离改成 `kSplitRatios/kSplitFarLimit` 两张表（3 级/4 级只改表）。同机位 300 帧实测整帧 **2.19 / 2.50 ms**（近景/远景；混合开/关差 ≤0.01 ms）；**4096²** 需 +0.27~0.37 ms 与 +150 MB、**4 级** 需 +0.06~0.09 ms 但常量缓冲 624→688 B 且远级覆盖要另调，两者对照图均看不出近景变清晰 → **默认保留 3 级 × 2048² + 混合 0.12**（候选保留一行可切）。Release 全量重建 **0 warning / 0 error**；`--flow-sim --island 1` exit 0；`--dump-world --island 1 --verify-route` PASS（地标 4 个）。未动 `WaterPass` 根签名（V-25 另行协同），`GameContract.h` 零改动。见三·十七。**）此前 19:50（**P2 V-19 重开与状态复位完成（未提交，改动留在工作区）**：新增 `GameFlow::Reset()`（阶段回 `Intro`、用时/阶段计时清零、待发事件丢弃）、`WorldRuntime::ResetLevel()`（交互物状态机 + 推块行程 + 收集计数 + 海图迷雾/地标发现全部回初始）与 `GameSession::RestartLevel()`（角色回出生点、船回出生水域、存档点回出生点、模式/海图/漫游/演出状态全清）；**结算面板文案改为「`[E]` 关闭 - `[R]` 重新开始本关」**，面板可见时按 `R` 或通关后按 `R` 即整关重开（未通关时 `R` 仍是回存档点）；`Renderer` 消费重开边沿后 `CollectiblePass::Reset()` 重建收集物可视，交互物实例由 `SyncInteractables` 按复位状态自动回位。另修**出生取景**：`island_01.ini` 出生点 `(-22,149)` → **`(-22,143)`**（码头仍在 `(-22,151.3)`），Follow 机位不再落进船体/船帆；`--verify-route` 新增断言「出生点距码头 > 船体包围盒 4.50 m + 玩家半径 0.35 m」。Release 全量重建 **0 warning / 0 error**；`--flow-sim --island 1/2` 双 PASS（含「通关 → 重开 → 再通关」9+8 项新断言）；`--dump-world --island 1/2 --verify-route` 双 PASS（岛 1 出生点 h=3.08 / 距码头 8.30 m；岛 2 距码头 18.99 m）。`GameContract.h` 零改动。见三·十五。**）此前 19:22（**P2 主干 V-14 开场运镜 + V-15 登顶结算完成（未提交，改动留在工作区）**：① **V-14**：`GameFlow` 开场由 2.5 s 改 **3 s**（`kFlowIntroSeconds`），新增 `SkipIntro()` / `IntroProgress()`；`GameSession` 在 `Intro` 阶段**冻结玩法**（不接收移动/交互/海图/漫游），`Input::AnyPressed()` 支持「任意键（含鼠标键/滚轮）跳过」，跳过即把开场计时补满、下一帧推进到 `TO_LANTERN`（后续阶段判定不变）；`Camera` 新增演出机位接口 `SetCinematicOrbit / EndCinematic / FollowPose`，`Renderer` 按流程状态驱动——**从码头一侧海面上空 3 s smoothstep 推进到角色落位（落点 = 当前 Follow 机位，收束不跳镜）**，前 0.9 s 全屏黑场淡入，底部字幕条「神社之岛 - 第一关 登岛 / WASD 移动 / E 交互 / Tab 漫游镜头 / 任意键 跳过」（开场期间罗盘/目标行/横幅/[E] 提示全部隐藏）。② **V-15**：登顶（`stageChanged → Cleared`）那一刻进结算演出——**环绕运镜 3.6 s（≈120°）→ 1.1 s 弹金色横幅「第一关通关」+ 结算面板（用时取 `GameFlow::Elapsed()`、收集 `x/8` 取世界运行时当前计数、石灯 已点亮/未点亮）→ 按 `E` 关闭 → 0.55 s 镜头收束回 Follow → 回到可控状态**；阶段机不动（结算结束仍是 `Cleared`，上船后照原逻辑进 `Epilogue`「乘船离岛」）。`GameContract.h` 零改动；V-19 重开复位仍未做。见三·十四。**）此前 18:50（**P2 主干 V-12 + V-13 完成（未提交，改动留在工作区）**：新增 `src/gameplay/GameFlow.h/.cpp` 七阶段状态机（`Intro→ToLantern→ToRock→ToBlock→ToSummit→Cleared→Epilogue`，由交互物状态 + 登顶判定 + 是否在船上驱动，阶段只前进），`--flow-sim` 离线全链两岛 PASS；顶部罗盘读数下方新增「当前目标 : xxx」引导行（7 条阶段文案 + 前缀，`NavOverlay` 按 `s` 等比排版、横幅让位）；`NavState.objectiveX/Z` 改由流程阶段给出（罗盘菱形 / 屏外箭头 / 海图目标自动跟随），`GameContract.h` 零改动。**V-14 开场运镜 / V-15 登顶结算 / V-19 重开复位按用户要求仍未做**。见三·十三。**）此前 18:00（**文档口径统一（只改文档，未动代码逻辑）**：① L100 的 Pass 顺序补 `4 DEBRIS` 共 14 槽、说明收集物沿用计时槽 3「PROP」；② B-12 的「前半」旧标注 3 处统一去掉；③ GPU 区间统一为 **2.07~2.34 ms**；④ 同步 `ROADMAP_V2.md` / `COLLABORATION.md` / `README.md`，详见 `WORKLOG.md` 18:00 条。此前 17:45（**收集物可视外观完成（未提交，改动留在工作区）**：8 个收集点地上现在各有一件**程序化低模小物件**（海玻璃 / 贝壳 / 漂流木 / 铃铛 / 御守 / 小神像 / 旧铜钱 / 海图碎片，共 525 三角），沿用 `Prop.hlsl` 的 Ramp 着色（Cel 行 0）+ inverted-hull 墨线，**未新增 HLSL、无外部模型/第三方依赖**；物件**悬浮 0.95 m 并缓慢自转**（相位错开）、统一 0.05 自发光；**被拾取那一刻 0.22 s 缩没**，同时**复用碎屑粒子池**放 12 颗 HDR 暖金闪屑（0.28~0.46 s 缩没回收，播完无残留）；实例数据每帧 384 B 走 `UploadArena`（不触发 GPU flush）。`GameContract.h` 零改动。Release 全量重建 **0 warning**；`--dump-world --island 1/2 --verify-route` 双 PASS；实机整帧 GPU **2.07~2.34 ms**（改前 2.10 ms）；临时钉位截图确认整条渲染链真的出图。见三·十二。**）此前 17:05（**路线 B B-09 收集物数据与拾取完成（未提交，改动留在工作区）**：岛 ini 新增 `[collect.01]`~`[collect.08]`（`pos` / 可选 `radius` / `name`），`IslandDesc` 解析成 `collectibles` 列表；`WorldRuntime::TryCollect` 在玩家进入半径时自动拾取，推既有 `EventType::Collected`（`param` = 已收集总数），已拾取点不再触发、不重复计数；两张岛各 8 点全部实测在可走陆地（`walkable=1`、`h ≥ 0.2 m`）且互不重叠；`--verify-route` 新增「恰好 8 个 / 陆地且不淹 / 两两不重叠 / 整链模拟 8/8 且 param 1..8 连续 / 已拾取不重复计数」校验。Release 全量重建 **0 warning**；`--dump-world --island 1/2 --verify-route` 双 PASS。`GameContract.h` 零改动。见三·十一。**）此前 16:45（**击碎岩石的碎石粒子完成（未提交，改动留在工作区）**：岩石击碎那一帧在原位置播放 **44 块低模碎石 + 9 团尘土**——碎块是程序化八面体（非均匀形状 + 自转 + 地面反弹 + 末尾缩小消失），走 `StylizedShade`（Ramp 行 0 Cel 色阶）+ CSM 阴影 + 距离雾，颜色沿用 `rock_block` 顶点基色；尘土是相机朝向软圆 billboard（alpha 混合、不写深度），颜色取 **Ramp 行 4 岩石渐变浅色端**。新增 `passes/DebrisPass` + `shaders/Debris.hlsl`，插在道具与全屏描边之间（新 Pass 4「DEBRIS」，HUD 分项可见）；**岩石原有的 scale=0 隐藏逻辑零改动**，粒子池播完自清、无粒子时不提交任何 Draw。数量/初速/寿命/重力走 `DebrisPass::Params` 常量，岛 ini 可加 `[fx.debris]` 覆盖。Release 全量重建 **0 warning**；`--dump-world --island 1 --verify-route` 双 PASS；实机真实交互链（用户走到 `1_rock_01` 按 `E`）日志 `[FX] 岩石击碎 @(30.0,34.6,60.0)：碎石 44 块 + 尘土 9 团`，截图可见碎块、整帧 GPU **2.10 ms**（连续探针叠加、接近满池仍远低于 4 ms）。见三·十。**）此前 16:00（**渲染线 P3 第一步 V-20 完成（Poisson Disk 软阴影，未提交，改动留在工作区）**：`SampleShadow` 由固定 3×3 PCF 改为「**中心像素 0/1 判定 + 8 个八边形半影探针 → 仅在半影区展开 16 点 Poisson Disk**」，整盘按**每像素 interleaved gradient noise 角度旋转**（无时间项，TAA 下不闪、无重复条带）；核半径按级联递增（近 1.0 / 远 2.5 texel）且可用 `shadowParams.z` 统一缩放、纹素尺寸改由 `shadowParams.w` 传入；采样数/核大小集中在 `StylizedLighting.hlsl` 顶部 4 个 `#define`。**实测整帧 GPU 2.28 ms（旧 2.29 ms，噪声内，远低于 4 ms 预算）**，半影外每像素仍是 9 次比较（与旧 3×3 相同）。Release 0 warning；`--dump-world --island 1 --verify-route` 双 PASS；未动 `WaterPass` 根签名（V-25 另行协同）。见三·九。**）此前 15:30（**路线 B B-10 收尾完成（推块 0.3 s 缓动 + 到位音效 + 存档点双向同步，未提交，改动留在工作区）**：`InteractableSystem` 新增 `Update(dt)`——推块每档 0.3 s smoothstep 缓动，`m_pushDist` 记「已排队到哪一档」、`m_pushVis` 记视觉位置（渲染/碰撞/提示/目标箭头都跟视觉走），缓动中连按 `E` 只排队下一档（不跳档），**每档落地补一次 `InteractableChanged(param=2)` 音效点**，最后一档落地才 `Done`（落点由段终点直接赋值，槽位不漂）；`--verify-route` 的模拟链每轮快进缓动落地，±0.05 m 校验照旧 PASS；`GameSession::ResetToSavePoint` 与 `LastSavePoint` **双向同步**（灯位 ↔ `m_saveX/Z`，无灯时把出生点写回交互系统），站位避让偏移改按「存档点是否与石灯重合」判定。Release 0 warning；`--dump-world --island 1/2 --verify-route` 双 PASS；临时探针 19 项全 PASS（0.30 s 精确 1.60 m、60 fps 单帧位移 ≤0.133 m、连按后精确 6.000 m）。`GameContract.h` 零改动。**）此前 15:15（**路线 B P0 批次二完成（`StylizedIsland_B_后续工作计划.md` B-10 推块槽位与多档推进，未提交，改动留在工作区）**：ini `[interact.xx]` 新增 `target = x, z`（凹槽位）与 `step`（每档米数）；`InteractableSystem` 记录推块行程、每按一次 E 只前进一档（未到位保持 `Available`），**石块真正进槽位才转 `Done`**，因此 `summit_requires` 引用它时才解锁登顶前置；`VerifyRoute` 扩到「模拟链反复触发至收敛 + 推块到位 ±0.05 m + 槽位/沿途陆地 + 整链后前置全 Done」；`Props` 逐档同步石块实例位置、`GameSession` 面向石块当前位置；两张岛 ini 已补 `target`（各 6 m / 4 档）。Release 0 warning；`--dump-world --island 1/2 --verify-route` 均 PASS（槽位 h 32.70 / 45.13，沿途陆地 100%）。未做 0.3 s 缓动与音效，`GameContract.h` 零改动。**）此前 15:05（**路线 B P0 批次一完成（`StylizedIsland_B_后续工作计划.md` B-13 / B-12 / B-11，未提交，改动留在工作区）**：① **B-13 地标 kind 落库**——`IslandDesc` 新增 `LandmarkKindToPinKind()`（kind 字符串 → 0~7，顺序对齐 `NavOverlay.cpp` 的 `kLandmarkTags`，未知 → `kLandmarkKindUnknown=8` 由 C 回退「地标」），`MapBaker` 图钉不再写 0 占位；② **B-12 事件 `islandId` 去硬编码**——`InteractableSystem::SetIslandId`（`WorldRuntime::BuildIslandCpu` 注入 `desc.id`）替换 `PushEvent` 里的 `1`，并在交互完成处补上 `ObjectiveChanged` 生产者；③ **B-11 登顶判定接线**——`[route] summit_radius / summit_requires` 解析 + `GameSession::Update` 每帧 `OnFoot` 调 `CheckSummit`（未满足前置不触发、满足后恰好一次），两张岛 ini 已补齐。Release 0 warning；`--dump-world --island 1/2 --verify-route` 均 PASS（图钉 kind=7/4/3/1 与 5/1/7/1）；临时探针验证「前置未完成 0 次触发 / 前置完成恰好 1 次」后已删除重编；收集物（B-09）与 `NavState` 收集字段未动、`GameContract.h` 零改动。**）此前 14:20（**✅ 用户实机复测通过（2026-12-28 14:12，反馈「目前你说的我都能验证了」）**：石灯唯一可交互 + 按 `E` 点亮纸窗暖橙发光 + `R` 回石灯、地藏等装饰按 `E` 无反应属正常、原神式鼠标自由视角（鼠标移动直接转镜头、无需右键）、`M` 海图 / `Tab` 漫游 / 失焦自动释放光标、`--start=boat` 航行与回正均正常；唯一反馈「鼠标左右转向反了」已修（`a82a638`：`m_followYaw += dx·kFollowYawPerPixel`）。** 本轮未单独复测：`1_rock_01` 击碎岩石、`1_block_01` 推石块到槽、发现横幅/音效听感、`--island 2`。此前（14:10）：**石灯交互修复 + 原神式鼠标自由视角（用户反馈「图中右边那个不是石灯/石灯无法交互」与「镜头要随鼠标移动转动，类似《原神》」）**：① 删除 `Props::Place()` 全部 7 个装饰石灯（与唯一可交互石灯同款外观却按 `E` 无反应，是「找不到/误认石灯」的根因），场上只剩唯一可交互石灯，并把 `island_01.ini` 的 `1_lantern_01` 从水井旁 `(79,-7)` 迁到出生上坡主路径旁 `(-20,134)`（出生后朝岛心约 15 m 即见 `[E] 点灯`）；`lantern_glow` 重做为六边形发光罩（半径 0.218 / y 1.095~1.485 / HDR 暖橙 `1.7,1.05,0.40`），与灯体同落点同缩放，点燃后整扇纸窗透出暖橙光；② `Window` 启 Raw Input（`RegisterRawInputDevices` + `WM_INPUT` → `Input::OnMouseDelta`）+ `SetActiveCapture/ApplyMouseCapture`（游玩态持续捕获光标：隐藏 + 居中；海图 / `Tab` 漫游 / 失焦 / 非前台自动释放）；`Camera::UpdateFollow` 重写：鼠标增量直接转 yaw/pitch（`0.0032` / `0.0026` rad/px，单帧 ±200 钳制），**无需按右键**；俯仰 `[-0.30, 1.35]`，`ClampFollowPitchToGround` 抬头贴地/入水自动抬回；**步行镜头完全由玩家控制不回正**，航行鼠标空闲 2.2 s 后缓慢回正到船尾；`Renderer::WantsMouseLook()` 闸门 + `main.cpp` 每帧 `SetActiveCapture`。Release 0 warning、离线 `--dump-world/--verify-route PASS`、3 种启动冒烟 PASS（「Raw Input 鼠标已启用」「交互物实体 1_lantern_01 @(-20.0, 134.0) h=4.65」）、`SendInput` 鼠标注入 + 截图验证通过（右移 120 px → camYaw 2.993→2.609，按 `E` 触发 `1_lantern_01 LIGHT` 后纸窗变暖橙），**待用户实机复测**。此前：**第三人称角色转向修复（用户反馈「只能朝一个方向前进」）**：`PlayerController` 原用自身 `yaw`（仅交互 `FaceToward` 时变）旋转输入，角色永不转身、A/D 仅横移；现改主流第三人称 camera-relative 移动（`SetViewYaw(NavState.viewYaw)`，W 朝屏幕里 / A·D 朝画面左右 / S 朝镜头回来）+ 朝向 16/s 最短弧指数平滑转身（90°≈0.12 s、180°≈0.19 s，被挡也转身）；出生/`R` 重置面向岛心；`GameSession::Update` 每帧注入视角朝向、`Renderer` 启动写入首帧 `viewYaw`；Follow 相机步行移动中不自动回正、停步/站立后回正到背后（防相机相对输入绕圈）。Release 0 warning，临时探针 + `PostMessage` 按键注入已验证 D/W/A/S 四向位移与转身、停步回正，探针已移除；冒烟通过。此前：**P1 世界运行时接线（V-07~V-11）代码已完成，Release 0 warning、启动冒烟与离线校验通过，待用户实机复测**：`WorldRuntime` 接入 `Renderer`/`GameSession`（`LoadIsland(1)`、ini seed 生成地形、`BuildIslandCpu(&terrain)` 烘焙海图/初始化 3 个交互物）；`PlayerController`/`BoatController` 改走 `QuerySurface`；交互物实体化（石灯 `stone_lantern`+`lantern_glow`、岩石 `rock_block`、石块 `stone_block`）与 XZ 碰撞；`E` 优先触发最近可交互物（角色自动面向）否则上下船；事件语义理顺（Break/Push 改发 `InteractableChanged` param 0/1/2，不再 `Collected`）；`NavState` 填全（提示/目标/真实海图底图·迷雾·地标/`viewYaw`/`showCompass`）；开局「发现新岛」横幅、迷雾揭示与地标发现、`R` 回最近石灯；**码头/出生点从东岸陡滩 (59.6,135.2)/(60.6,133.5) 迁到西南缓滩 `spawn(-22,149)` / `dock(-22,151.3)`**，并修 `Props::Place()` 清 `hero` 实例、船实例全模式跟随 `BoatPose`、`PlaceAt` 船头朝外海。此前：**P0 止血（V-01~V-06）与 P0.5 漫游镜头（V-38~V-42）/非漫游导航恢复均已获用户实机确认（「已正常」）**；路线 A/B/C 已合入 `main`）。

---

## 一、一句话现状

**当前（2026-12-29 15:58）**：第一关「神社之岛」的**玩法主线、画面（赛璐璐阴影 Tier1/Tier2）、主角（KayKit Knight）全部完成并实机确认**，**P5 收口完成并已提交 `main`（`0eb235d`，含 V-33 音效、V-34 HUD、V-35 文档、V-36 演示材料与 V-37 质量门）**；**P5+ V-43 山顶正午过曝修复** 与 **V-17 可选 `save.ini` 落盘存档** 已完成（工作区未提交）。剩余可选：V-22 PCSS / 多岛加载，以及两张待真人补拍的演示截图（推石块特写 / 登顶结算，见 `DEMO_SCRIPT.md` §3）。当前整帧 GPU **1.938 ms**（预算 16.7 ms），Release **0 warning / 0 error**，全部离线自检（`--hero-check` / `--anim-sim` / `--flow-sim` / `--verify-route` / `--audio-check`）PASS；**所有改动仍在工作区未提交**。

原生 **D3D12 + SM 6.x / DXC** 从零手写的程序化海岛 Demo，画风 = 二次元风格化（原神式 Cel 色阶 + 收敛高光）融合 **《风之杖 HD》**（卡通动态海水 + 圆润夸张道具比例）。**渲染里程碑 M0 ~ M5b 全部完成并实机确认**（HDR + SSAO + Bloom + ACES + TAA + 全屏深度/法线描边 + 地形细节法线 + 多尺度远海）。**M6（HUD 环境调参面板）经讨论取消并已回退**：后续按游戏做，场景固定、太阳/天空/雾/风/水参数写死，不做运行时环境调参；动态天气留到后续再议。**M7 性能收口代码与文档已完成**（`docs/PERFORMANCE.md`、HUD `VRAM` 读数、`F9` 设备丢失重建演练），待实机演练确认。

**路线 A / B / C 已全部交付并合入 `main`**（A = 角色/相机/驾船，B = 世界数据/地图烘焙/交互物，C = 罗盘/海图 UI/音效占位），**P0 止血（V-01~V-06）与 P0.5 漫游镜头（V-38~V-42）及非漫游导航恢复均已获用户实机确认**：默认真实玩法 + Follow 相机、交互键统一 `E`、导航叠层常驻并读 `GameSession::Nav()`、`mapOpen` 单一状态机、`Tab` 进出 Orbit 自由相机、`Esc` 三层。**P1 世界运行时接线（V-07~V-11）已完成并获用户实机复测通过（2026-12-28 14:12）**：`WorldRuntime` 接入 `Renderer`/`GameSession`，`QuerySurface` 替换角色/船地形查询，交互物实体化+碰撞，`NavState` 填全（真实海图/迷雾/地标/提示/目标/`viewYaw`），`E` 触发点灯/击碎/推石块，码头与出生点迁至西南缓滩（东岸旧点不可走）；随后 **第三人称相机相对移动 + 平滑转身**（`83c3c01`）、**石灯唯一化 / 迁至出生上坡 `(-20,134)` / 纸窗六边形发光罩** 与 **原神式鼠标自由视角**（`45246e3`）、**水平转向取反**（`a82a638`）均已实机确认（石灯点灯发光、鼠标直接转镜头、海图/漫游/失焦释放光标、航行回正均正常；本轮未单独复测：击碎岩石、推石块到槽、横幅/音效听感、`--island 2`）。**上述各项此后均已补齐并完成：P1.5 主角（2026-12-29 02:30）、P2 第一关目标链 V-12~V-19（12-28 18:50~19:50）、P3 阴影 Tier1（V-20/V-21/V-23/V-24/V-25/V-27）、P4 氛围（V-28/V-29/V-31/V-32）；当前只剩 P5 收口（V-35 文档 / V-36 演示 / V-37 合入），详见 `ROADMAP_V2.md` 与三·二十一~三·二十六。**

**路线 B P0 批次一（2026-12-28 15:05）已完成**：海图 4 个地标 `kind` 从 ini 真实落库（不再是全部「山顶」，未知 kind 回退「地标」）、世界事件 `islandId` 改由 `IslandDesc.id` 注入（不再写死 1）并补上 `ObjectiveChanged` 生产者、登顶判定接线（`[route] summit_radius / summit_requires`，`OnFoot` 每帧判定，未满足前置不触发、满足后恰好触发一次）。见三·六。

**路线 B P0 批次二（B-10，2026-12-28 15:15）已完成**：ini `[interact.xx]` 支持 `target = x, z` 凹槽位与 `step`，推石块改为**多档推进**（每按一次 `E` 前进一档，石块走进槽位才 `Done`），因此 `summit_requires` 里的「推块」不再是按一下就白送；`--verify-route` 增加推块到位/槽位落点/沿途陆地/整链后前置全 Done 四项检查。见三·七。

**路线 B B-10 收尾（2026-12-28 15:30）已完成**：推石块每档补 **0.3 s smoothstep 缓动**（缓动中连按 `E` 只排队下一档，不跳档；落地那帧位置直接取段终点，槽位落点仍精确），**每档落地补一个音效点**（`InteractableChanged(param=2)` → C 的 `BlockPushed`），最后一档落地才转 `Done`；`ResetToSavePoint` 的 `m_saveX/Z` 与 `LastSavePoint` 改为**双向同步**，存档点坐标不再两处漂移。见三·八。

**渲染线 P3 第四步 V-25（2026-12-28 21:55）已完成**：水面开始接收人物 / 船只 / 岸边物体的投影 —— `Water.hlsl` 直接 `#include` 复用 `SampleShadow`（与地形 / 植被 / 道具同一套 V-20 软阴影 + V-21 级联混合），采样点取水面交点抬 2 cm、法线固定 up（避免动画法线把 bias 抖成闪烁）；太阳高光乘 `shadowVis`，水体 / 泡沫 / 格网 / 反射在混合后统一乘冷调压暗（`SI_WATER_SHADOW_STRENGTH 0.75` / `SI_WATER_SHADOW_TINT (0.62,0.76,0.95)`），**`alpha` 与反射 / 透明混合链一行未改**。`WaterPass` 根签名只补 `s1` 比较采样器（`t2` 阴影数组本就在共用的 4 张 SRV 表；阴影常量本就在 `b0`），未新增描述符槽、`PerFrameConstants` 仍 624 B。路线 A 的 `b1` 航迹常量 / `waterFx` / 水深分层 / 泡沫 / 反射与根参数编号全部未动，只有航迹泡沫在影内跟水体一起冷调压暗。实测整帧 1.49~2.19 ms（水面 0.37~0.81 ms）。见三·十九。

**渲染线 P3 第三步 V-23 + V-24（2026-12-28 21:40）已完成**：Ramp **行 0 三个通道 = 三级阴影色阶**（R 亮部 / G 阴影部 / B 闭塞暗部，`SoftStep` 分段保留卡通感），参数集中在 `StylePack::CelRamp`；`StylizedShade` 的直射项仍乘连续 `shadow`，所以 **V-20 软阴影边缘与 V-21 级联混合不受影响**；阴影侧环境光换冷色相 + 分档，交界处一条 `1.10/1.02/0.92` 的窄暖带只乘直射光（太阳侧），Rim 在影里保留 35%。亮部（23.4% 像素）**−0.4%**、阴影 −21%、暗部 −40%，整帧 1.80 → 2.23 ms（远低于 4 ms）。见三·十八。

**渲染线 P3 第二步 V-21（2026-12-28 21:10）已完成**：级联交界处 `viewDist` 落入本级远端 12% 时与下一级按距离 `lerp`，级联接缝消失；同机位实测整帧 **2.19 / 2.50 ms**（混合成本 ≈0）。4096²（+0.27~0.37 ms、+150 MB）与 4 级（+0.06~0.09 ms、常量缓冲 624→688 B）对照图均看不出近景更清晰，**默认保留 3 级 × 2048² + 混合 0.12**。见三·十七。

**渲染线 P3 第一步 V-20（2026-12-28 16:00）已完成**：CSM 阴影采样从「固定 3×3 PCF」升级为「**中心 0/1 判定 + 半影区 16 点 Poisson Disk + 每像素旋转**」，阴影边缘由硬变柔、只在半影付费；实测整帧 GPU **2.28 ms**（旧 2.29 ms），仍在 4 ms 预算内。见三·九。

**击碎岩石的碎石粒子（2026-12-28 16:45）已完成**：岩石击碎瞬间在原位置播放 **44 块低模碎石 + 9 团尘土**（八面体碎块飞散 + 地面反弹 + 末尾缩小消失；尘土为 Ramp 行 4 浅色软圆 billboard），颜色走既有 Ramp 色阶、风格与 Q 版低模一致；数量/初速/寿命/重力为 `DebrisPass::Params` 常量并支持岛 ini `[fx.debris]` 覆盖；岩石原有隐藏逻辑未动，粒子播完不留残留实例，无粒子时不提交 Draw。实机真实击碎触发 `[FX] 岩石击碎 @(30.0,34.6,60.0)`，整帧 GPU 2.10 ms。见三·十。

**路线 B B-09 收集物（2026-12-28 17:05）已完成**：两张岛 ini 各 8 个 `[collect.01..08]`（世界坐标 + 拾取半径 1.6 m + 中文显示名），`IslandDesc::collectibles` 解析成列表；`WorldRuntime::TryCollect(x,z)` 在玩家进入半径时自动拾取并推 `EventType::Collected`（`param` = 拾取后总数，C 的横幅「收集 n / 8」与海图进度直接消费），已拾取点跳过、不重复计数；`GameSession::Update` 步行且未开图时每帧驱动。`--verify-route` 新增 4 组校验（8 个数量 / 陆地且不淹 / 两两不重叠 / 整链模拟 8/8 且 param 1..8 连续、已拾取不重复计数）。`GameContract.h` 零改动。见三·十一。

**收集物可视外观（2026-12-28 17:20）已完成**：八件程序化低模小物件（海玻璃 / 贝壳 / 漂流木 / 铃铛 / 御守 / 小神像 / 旧铜钱 / 海图碎片，共 525 三角）落在 8 个收集点上，复用 `Prop.hlsl` 的 Ramp 着色与描边（无新着色器、无外部模型）；**悬浮 0.95 m + 缓慢自转**、**拾取瞬间 0.22 s 缩没**，并**复用碎屑池**放 12 颗 HDR 暖金闪屑（短促、播完回收）。HUD 三角/DC 计入、整帧 GPU 仍 **2.07~2.34 ms**。见三·十二。


**P2 V-19 重开与状态复位（2026-12-28 19:50）已完成**：`GameFlow::Reset()` + `WorldRuntime::ResetLevel()` + `GameSession::RestartLevel()` 把「流程阶段 / 交互物（石灯·岩石·石块）/ 推块位置 / 收集计数 / 存档点 / 海图迷雾与地标 / 角色与船 / 演出状态」一次性复位；结算面板文案改为「`[E]` 关闭 - `[R]` 重新开始本关」，面板内或通关后按 `R` 即重开（未通关时 `R` 仍是回存档点）；`--flow-sim` 加「通关 → 重开 → 再通关」用例，两岛 PASS。另修出生取景：`island_01.ini` 出生点后撤到 `(-22,143)`（码头仍 `(-22,151.3)`），Follow 机位不再穿船体/船帆，`--verify-route` 断言出生点在船体包围盒外。`GameContract.h` 零改动。见三·十五。

**P2 主干 V-14 + V-15（2026-12-28 19:22）已完成**：开场 **3 s 运镜**（码头一侧海面上空 → 角色落位，落点即 Follow 机位）+ **全屏淡入** + 底部字幕（标题 / 首操作提示 / 任意键跳过），**任意键（含鼠标键 / 滚轮）跳过**、跳过即落到正常游戏视角且不影响后续阶段判定；登顶触发 **环绕运镜 3.6 s → 金色横幅「第一关通关」+ 结算面板（用时 / 收集 x/8 / 石灯状态）→ 按 `E` 关闭 → 0.55 s 镜头收束 → 回到可控**，结算结束阶段仍为 `Cleared`，上船后照原逻辑进「乘船离岛」。`GameContract.h` 零改动；**V-19 重开复位仍未做**。见三·十四。（`--flow-sim --island 1/2` 与本轮改动无关，仍双 PASS。）

**P2 主干 V-12 + V-13（2026-12-28 18:50）已完成**：新增 `src/gameplay/GameFlow.h/.cpp`——**七阶段状态机** `Intro→ToLantern→ToRock→ToBlock→ToSummit→Cleared→Epilogue`，由交互物状态（石灯/岩石/石块 `Done`）+ 登顶判定 + 是否在船上驱动，阶段只前进、缺类自动跳过，阶段变化发 `ObjectiveChanged`；`--flow-sim` 离线全链（**两岛 PASS**，25 项含目标点与交互物位置一致、事件 `param` 1..6 连续）；顶部罗盘读数下方新增 **「当前目标 : xxx」** 引导行（7 条阶段文案 + 前缀），`NavState.objectiveX/Z` 改由当前阶段给出——**罗盘菱形 / 屏外箭头 / 海图目标自动跟着阶段走**。V-14 开场运镜与 V-15 登顶结算已由 19:22 一轮补齐（见上条），**V-19 重开复位仍未做**。见三·十三。


## 二、怎么跑

```powershell
# 最省事：双击仓库根目录 一键启动StylizedIsland.bat（编译 Release 并启动，**默认真实玩法**：Follow 相机 + WASD 移动 / E 交互 / M 海图）
# 路线 C 假数据演示（带 --demo-ui）：一键启动StylizedIsland.bat /demo（/plain 等无参别名仍为真实模式）
# 只编译：一键启动StylizedIsland.bat /buildonly，或在 StylizedIsland 目录内
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Configuration Release

# P2 V-12：第一关流程离线全链自检（不建窗口/GPU；七阶段 INTRO→…→EPILOGUE，两岛均 PASS）
bin\StylizedIsland.exe --flow-sim --island 1
bin\StylizedIsland.exe --flow-sim --island 2

# P5 V-33：音色离线自检（不建窗口/声卡；逐个核对时长/峰值/首尾样本/削波/直流，13 项全 OK）
bin\StylizedIsland.exe --audio-check
```

- 环境：Windows 10 2004+/11、VS 2022（MSVC v143, C++20）、Windows SDK 10.0.26100、支持 D3D12 FL 12_2 的显卡。**零第三方依赖**（不用 ImGui / DirectXTK / d3dx12 / D3D12MA；HUD 为自绘位图字体：内嵌 ASCII 5×7 点阵 + 运行时 GDI 宋体 12/16/24 px 中文点阵，界面文案集中在 `src/ui/UiText.h`）。
- 新增 `.cpp/.h/.hlsl` 必须登记进 `StylizedIsland.vcxproj`；着色器在 `shaders/`，编译后由 PostBuildEvent 同步到 `bin/shaders/`；道具数据在 `assets/props.siprop`（由 `tools/bake_props.py` 离线烘焙）。
- 实测机：RTX 3060 Laptop，1920×1080，Release：**TRI ≈ 311,600 / DC 98 / GPU ≈ 2.1~2.6 ms / CPU ≈ 4~7 ms / 显存估算 ≈ 150 MiB**（M7 实测；完整预算表见 `docs/PERFORMANCE.md`）。

### 当前按键（HUD 上有提示）

| 键 | 作用 |
|---|---|
| WASD / Shift | 角色移动 / 冲刺（Sailing 时为船的推进与转向） |
| 鼠标移动 / 滚轮 | 相机自由视角（原神式：游玩态光标常驻捕获，鼠标直接转镜头，俯仰 -17°~77°，向上看贴地自动抬回）/ 推拉（默认 Follow 跟拍角色/船；步行不回正，航行鼠标停 2.2 s 后回船尾；开海图 / `Tab` 漫游 / 失焦时释放光标） |
| **E** | **交互**：上船 / 下船 + 点灯 / 击碎岩石 / 推动石块（P0 V-04 统一为 `E`；提示 `[E]` 上船·下船·点灯·击碎·推动） |
| R | 游玩态：回存档点 / 重置场景（Follow 下相机直接复位到角色身后）；**漫游态**：相机复位到进入漫游时的机位（不重置存档） |
| M | 开 / 关实时海图（开图冻结操控与相机；图内：滚轮缩放 0.5~3× / 左键放钉或拖动 / 右键删钉 / 方向键平移；漫游态忽略） |
| **TAB** | **进入 / 退出漫游镜头**（Orbit 自由相机：`WASD` 平移 / `Shift` 加速 / `Q` 降 `E` 升 / 左键或右键拖拽旋转 / 滚轮推拉 / `R` 相机复位 / `TAB` 或 `ESC` 返回；隐藏罗盘/提示/箭头/横幅；海图打开 / 上下船过渡中忽略） |
| F1 / V | 显隐调试面板（`--demo-ui` 下默认收起；展开时罗盘/横幅自动下移让位） / 垂直同步 |
| **O / B / N / T** | **描边 / Bloom / SSAO / TAA 开关（对比用）** |
| F9 | 设备丢失恢复演练：重建全部 GPU 资源（调试用；F1 面板的按键行已标注，正常游玩不需要） |
| ESC | 三层：先关海图（若开）→ 再退漫游镜头（若在漫游）→ 最后退出（`Renderer::HandleBack`） |

> 太阳/时段/雾/风/水等环境参数在代码里固定（`Renderer::RecomputeSun` 与各着色器常量），运行时没有调参入口；HUD 只显示性能数据（含 `VRAM … MB` 显存读数）+ 相机操作与上述开关提示。启动参数 `--test-device-lost` 会在运行中自动重建 GPU 资源 3 次（演练用）。

### 路线 C 演示模式（`--demo-ui` 假数据源，默认**不**开启）

```powershell
一键启动StylizedIsland.bat             # 双击/命令行：编译 Release + 启动真实玩法（不带 --demo-ui；Follow 相机 + 真实位姿）
一键启动StylizedIsland.bat /demo       # 带 --demo-ui：假位姿/假事件驱动罗盘、提示、事件横幅、M 键海图
bin\StylizedIsland.exe --demo-ui       # 绕过脚本直接启动假数据演示
```

> **P0 后口径**：导航叠层 **始终 Build/Render**（不再被 `--demo-ui` 门控）；真实模式直接以 `GameSession::Nav()` 为数据源——目前只有位姿 / `onBoat` / `canLand` / `mapOpen` / `activeIsland`，所以罗盘读数与 `M` 开图可用，但目标箭头、`[E]` 提示与海图底图显示占位 /「海图数据加载中」，待 P1 接 `WorldRuntime` 后填。`--demo-ui` 只作假数据源开关（假位姿 / 假事件 / 叠层自管 `M` 与 `Esc`）；真实模式的 `mapOpen` 只由 `GameSession` 一处管理（`M` 翻转、`Renderer::HandleBack` 关图、`WantsFreeCursor` 同源）。

| 键 | 作用 |
|---|---|
| M | 开 / 关实时海图（开图冻结相机与演示时钟；关图恢复） |
| 滚轮（图内） | 缩放 0.5 ~ 3.0× |
| 左键（图内） | 原地点击 = 放图钉（上限 8）；按住拖动 = 平移海图 |
| 右键（图内） | 删除光标 26 px 内最近的图钉（开图期间右键不再触发相机鼠标捕获） |
| 方向键（图内） | 平移海图 |
| ESC | 三层：海图打开时先关图 → 漫游中退漫游 → 再按退出 |
| TAB | 进入 / 退出漫游镜头（`--demo-ui` 演示层在漫游中隐藏、假时钟冻结；M 演示海图打开时忽略） |
| F1 | 展开 / 收起左上角调试面板（**默认收起**；叠层始终显示，面板展开时罗盘/横幅自动让到面板下方） |

> `--demo-ui` 启动后左上角调试面板默认收起，画面为正常游戏状态（界面全中文）：**罗盘带贴屏幕顶部居中（top = 20·s）**，带下 `航向 xxx 西` 行、目标菱形 + `目标 xx 米` 标签、事件横幅在罗盘下方居中、`[E] 上船/点灯/…` 提示在屏中下，调试面板多一行「导航 : 演示界面」。演示假数据：假岛半径 192 m / 地图 504 m、玩家绕岛心 68 m 圆环行走并揭示迷雾（半径 104 m）、6 个地标（1 个已发现）、假船/假目标、5 段 `[E]` 提示轮换、48 s 一轮 7 条事件横幅。真实模式（默认）下叠层布局相同，但数据来自 `GameSession`（当前仅位姿/`onBoat`/`mapOpen`），没有「导航 : 演示界面」行。

## 三、已完成（渲染线）

| 里程碑 | 内容 | 状态 |
|---|---|---|
| M0 | Win32 + D3D12 窗口、Flip 交换链 ×3（AllowTearing）、HUD、GPU 逐 Pass 计时、设备丢失重建 | ✅ |
| M1 | 程序化地形（高度场 + 侵蚀 + splat + 网格）、解析天空、CSM×3 阴影、Cel 光照、环绕相机、太阳调参 | ✅ |
| M2 | 分层海水（深度分层色 / 白沫 / 法线 / 菲涅尔 / 高光 / 水下焦散）+ 卡通云（穹顶 FBM + 视差云团） | ✅ |
| M3 | 植被：树 182 / 灌木 162 / 岩石 141 / 草 20,000（程序化低模 + 实例化 + 风场 + 双面草光照 + 投影） | ✅ |
| M4 | 和风地标道具 26 实例 / 13 种网格（鸟居、石灯、水井、小祠、地藏、长椅、樱花、竹、倒木、木拱桥、芦苇、石墙、栅栏 + 程序化小帆船）+ 接触阴影 + 细描边 + 风摆/船随波 | ✅ |
| M4.5 | 风之杖 HD 方向：Voronoi 泡沫格网 + 深蓝暗环、Cel 涌浪色带、顺风白浪、岸线同心泡沫环、小船泡沫环；岩石改水密 80 面圆润块面；道具整体放大 ~1.5×、木桥提亮；水面花纹屏幕足迹抗锯齿 + 掠射角淡出（修低角度撕裂） | ✅ 实机确认 |
| **M5a** | **后处理管线**：场景目标改 **RGBA16F HDR** → 半分辨率 SSAO（12 采样半球 + 深度双边模糊）→ 4 级 Bloom 金字塔（风之杖式柔光，按亮度取阈值）→ ACES 色调映射（曝光 0.92、对比 1.06、高光回补饱和、抖动）→ HUD 画在映射后的后台缓冲；**远景海面补强**：近/中/远三组顺风方向涌浪（λ≈60/190/470 m，按像素足迹交棒）、近/中两层顺风白浪 + 峰顶白沫、菲涅尔反射保海水本色、偏蓝海雾与干净海天分界；`B`/`N`/`O` 可开关对比 | ✅ 实机确认（19:26 俯视复核通过） |
| **M5b** | **TAA + 全屏描边 + 地形细节法线**：TAA（Halton(2,3) 16 相位 ±0.5 px 投影抖动 + `prevViewProj` 重投影 + 3×3 邻域 AABB clamp + 视深/位移校验，`T` 开关）；全屏深度/法线描边（Roberts Cross，PROP 之后 / VEG 之前执行，只描地形 + 道具，`O` 与几何描边一起开关）；地形两层程序化细节法线（λ≈0.55/2.3 m，幅值 0.085/0.070） | ✅ 实机确认（23:08 四张复测图：草绿 / 树冠无黑边 / 近景无流纹 / 俯视无黑点；截图 `M5b_final_*.png`）；25 日补修 TAA 静止相位冻结 |
| **M7** | **性能收口**：`docs/PERFORMANCE.md`（目标 vs 实测、Pass 耗时表、显存拆解 ≈ 153 MiB、已知瓶颈）；HUD 新增 **`VRAM … MB`**（DXGI `QueryVideoMemoryInfo` 本地段进程用量，每 0.5 s 刷新）；设备丢失重建收敛为 `Renderer::RebuildGpuResources(waitForGpu)`，新增 **`F9`** 手动演练与 **`--test-device-lost`** 自动重建 3 次 | ✅ 代码/文档完成；**`--test-device-lost` 实机演练通过（2026-12-29 13:40）**：3 次重建全部成功，每次重建都重新上传主角动画缓冲（15.79 MB），重建后主角/道具/水面/阴影均正常出图，`island.log` 无 ERROR |

当前 Pass 顺序（14 个，2026-12-28 实况，对齐 `Renderer::Frame` 的 `BeginPass` 槽号）：`0 SHADOW → 1 SKY → 2 TERRAIN → 3 PROP → 4 DEBRIS → 5 OUTLINE → 6 VEG → 7 WATER → 8 CLOUD → 9 TAA → 10 SSAO → 11 BLOOM → 12 POST → 13 HUD`（碎石粒子 Pass 插在道具之后、全屏描边之前，OUTLINE~HUD 整体顺延一位；**收集物 `CollectiblePass` 不占新槽**，与道具同用计时槽 3「PROP」；描边仍在植被之前执行，草/树不进深度、不被描黑）。
GPU 分项（M7 实测，ms）：SHADOW 0.29 / SKY 0.10 / TERRAIN 0.58 / PROP 0.00 / OUTLINE 0.03 / VEG 0.19 / WATER 0.69 / CLOUD 0.04 / TAA 0.10 / SSAO 0.11 / BLOOM 0.07 / POST 0.06 / HUD 0.01；整帧 2.60 ms（TRI 311,589 / DC 98 / CPU 6.78 ms / FPS 142.1）。该分项采于 M7 的 13 槽布局（无 `DEBRIS` 槽），V-20 软阴影 + 碎石 + 收集物加入后的最新整帧见三·九~三·十二（2.07~2.34 ms）。

## 三·二、路线 C（导航与界面）进度 —— `docs/WORKSTREAMS.md` C-01~C-07

| 项 | 内容 | 状态 |
|---|---|---|
| C-01 | `src/ui/NavOverlay.*` 叠层框架（SRV 分配、三 PSO、批次渲染、`GameContract.h` 草案、`--demo-ui` 假数据源、`Renderer/main` 接线） | ✅ 代码完成；10:45 界面文案全中文化（`src/ui/UiText.h`）+ `BitmapFont` 中文点阵（1024² R8 图集，ASCII 5×7 + 宋体 12/16/24 px × 3 档，最多 468 字）；**11:18 实机截图确认中文渲染正常** |
| C-02 | 顶部罗盘带（±65° 刻度 / 中文方位字 北·东北·东·… / `航向 236 西` 读数 / 目标菱形 + `目标 91 米`，朝向平滑） | ✅ 代码完成；**11:18 实机确认中文方位字/读数/`目标 91 米` 正常**；11:22 修复负航向（方位 180~360°）八方位字偏一档（`headingDeg` 先归一化到 [0,360)），用户复测读数正常 |
| C-03 | 屏中下 `[E]` 交互提示（淡入淡出）+ 事件横幅队列（6 种 `EventType`、去重、限流、滑入淡出）+ 屏外目标屏幕左/右边缘箭头（`目标 xx 米`、超半视场角淡入、呼吸、让开调试面板与 `[E]` 提示） | ✅ 代码完成；**11:18 实机确认 `[E] 上船` 与右侧屏外箭头「目标 91 米」正常**（截图 `C_demo_prompt.png`）；事件横幅实机待看（离线预览通过） |
| C-04 | `M` 实时海图（底图 + 迷雾着色、地标/船/目标/玩家箭头、指北框、比例尺、侧栏信息、无数据占位） | ✅ 代码完成；**10:16 实机确认开图；11:41 实机确认 2.66× 缩放 + 中文侧栏/图例/地标标签/指北「北」/比例尺「100 米」正常（截图 `docs/screenshots/C_demo_chart_pins_zoom.png`）**；切岛待逐项复核 |
| C-05 | 海图交互与状态（缩放 0.5~3×、拖动平移、放钉上限 8、右键删最近钉、方向键平移、切岛重置、Esc 分层）+ 探索进度展示 | ✅ 代码完成；**10:16 实机确认开图（海图/迷雾/地标正常）；11:41 实机确认 2.66× 缩放、放钉 8 / 8 上限、侧栏「收集 1 / 8   地标 4 / 6」进度行正常**（收集数由 `Collected` 事件 `param` 自计，同岛单调不回退、切岛清零，不改契约；地标数读 `LandmarkPin.discovered`）；删钉 / 平移 / 切岛 / `F9` 重建待逐项复核（离线 2.4× + 3 图钉布局见 `docs/assets/preview_c_map_zoom_pins.png`） |
| C-06 | `src/audio/Audio.*` 音效占位：XAudio2（`xaudio2.lib`，SDK 自带）优先 → `winmm` `PlaySound(SND_MEMORY\|SND_ASYNC)` 回退 → 静默；占位音色代码合成（22.05 kHz 单声道 PCM16，13 条），事件 → 音效映射（交互/登顶/收集/发现/存档/目标 + 开合图 + 上下船），不阻塞主循环 | ✅ 代码完成、Release 编译通过（xaudio2.lib / winmm.lib 由 `#pragma comment` 引入，未改 vcxproj 链接项）；**待实机听感确认** |
| C-07 | `docs/DEMO_SCRIPT.md`：10~15 分钟完整演示流程（启动→看岛→上船→出航→下船→登山解谜→登顶→海图/图钉→换岛→收尾）、`--demo-ui` 三分钟可跑版、截图归档清单、性能/VRAM 回填表、异常排查 | ✅ 初稿 + 中文界面文案已同步；离线整帧预览已归档（`docs/assets/preview_c_play_1080.png`、`preview_c_map_1080.png`、`preview_c_map_zoom_pins.png`、`preview_c_map_1440.png`），1080p / 720p / 2560×1440 三档布局核对通过（侧栏终点 689 / 459 / 919 < 990 / 660 / 1320）；**实机中文截图已归档 2 / 6**（`C_demo_prompt.png`、`C_demo_chart_pins_zoom.png`，旧英文版 `C_demo_map_1080p.png` 已移除）；待补拍 4 张（`C_demo_compass_banner` / `C_demo_chart` / `C_demo_summit` / `C_demo_720p`）与回填性能数据；完整流程待 A/B 路线合入后 CP4 走通 |

> 分支 `feat/c-01-navoverlay-shell` 已随 PR #1 合入 `main`（C-01~C-07 全部完成；余下 4 张实机截图与性能回填见 `DEMO_SCRIPT.md` §4）。叠层接入点：`GameSession` 填 `NavState` / `WorldEvent` 列表 → `NavOverlay::UpdateInput` → `NavOverlay::Build/Render`（HUD 末尾，P0 起恒开）；Esc 用 `Renderer::HandleBack()`、自由光标用 `Renderer::WantsFreeCursor()`。音效占位由 `Renderer::Frame` 4.1b 消费 `m_navEvents` + `mapOpen`/`onBoat` 跳变；演示脚本见 **`docs/DEMO_SCRIPT.md`**。

> 收集进度说明（给 A / B）：契约 `NavState` / `IslandMapData` 暂无 `collected` 字段，C-05 的「收集 n / 8」暂由 `Collected` 事件的 `param` 自计（`param` ≥ 1 视为收集后的总数，否则 +1；同岛单调不回退；`islandId` 变化或切岛清零；上限 8，对应 `UiText::BannerCollected` 的「收集 n / 8」）。若后续 A 在 `NavState` 追加 `collectedMask / collectedCount` 并按 RFC 冻结，C 只需把 `QueueEvents` 里的自计替换为读字段即可（显示层不变）。
>
> 界面上屏文案已全部中文化：调试面板/性能面板（含逐 Pass 中文名）、罗盘（方位字「北/东北/…」、`航向 236 西`、`目标 91 米`）、`[E] 上船/下船/点灯/击碎/推动`、事件横幅、海图标题/侧栏/图例/地标标签/指北「北」/比例尺「100 米」/操作提示。改文案只改 `src/ui/UiText.h`；新增汉字由 `UiText::Vocabulary()` 自动收集进图集（最多 468 字）；系统缺中文字体时启动 WARN 并降级 `?`。**给 A**：`ComposeHudData` 里现有文案已改走 `UiText::*`（排版未动）；A 新增行时请在 `UiText.h` 加条目并用 `UiText::*`（中文自动入图集），不要直接写英文/宽字符字面量。契约值（`promptKey` 等）仍为英文，显示层由 `PromptLabel()` 映射。
>
> 给 A 的 `viewYaw` 提醒：契约约定 `forward = (sin viewYaw, 0, cos viewYaw)`（视线方向），而 `Camera::Yaw()` 是**轨道角**（眼位方向 `(sin,cos)` 乘距离，`Camera::Forward()` 的朝向与之相反）——接真实相机时请传 `YawFromDir(cam.Forward().x, cam.Forward().z)`（即 `camYaw + π` 折回 `[-π,π]`），否则罗盘方位与屏外目标箭头会左右/前后颠倒。

## 三·三、合并后 P0 止血进度（2026-12-27 01:45，`ROADMAP_V2.md` V-01~V-06）

| 项 | 改动 | 状态 |
|---|---|---|
| V-01 | `mapOpen` 单一状态机：`GameSession::Update` 去掉 Esc 退出上报（恒 `return false`），`Renderer::HandleBack()` 真实模式读 `GameSession::MapOpen()` 并 `SetMapOpen(false)`，`WantsFreeCursor()`/`IsMapOpen()` 同源；`NavOverlay::UpdateInput(..., handleMapKeys)` 在真实模式不再改 `mapOpen`（只有 `--demo-ui` 自管 M/Esc） | ✅ 编译通过，待实机 |
| V-02 | 导航叠层始终 `Build/Render`（去 `m_demoUi` 门控）；真实模式 `NavState& nav = m_gameSession.Nav()`（C 的图内缩放/平移/图钉回写同一份状态）；`--demo-ui` 仅作假数据源（`m_navState` + `AdvanceDemo`） | ✅ 编译通过，待实机（真实模式海图/提示显示占位，P1 补数据） |
| V-03 | 根 `一键启动StylizedIsland.bat` 默认真实模式（`/demo` 才带 `--demo-ui`，`/plain` 保留别名）；`StylizedIsland/StylizedIsland.bat` 已删；默认相机在 `Renderer::Init` 调 `Camera::SnapFollowBehind(...)` 进 Follow；`ConsumeSceneReset()` 在 Follow 下相机回角色身后，Orbit 下仍 `Reset()` 全景；`C` 切 Orbit↔Follow 过渡期暂留 | ✅ 编译通过，待实机 |
| V-04 | 交互键统一 `E`：`GameInput.cpp` `'F'→'E'`；`Camera::UpdateOrbit` 移除 Q/E 升降（注释指向 P0.5 漫游镜头）；HUD 文案改「游玩 : WASD 移动 / Shift 冲刺 / 右键 环视 / 滚轮 推拉 / E 交互 / R 回存档点」 | ✅ 编译通过，待实机（新增汉字需确认图集未超 468） |
| V-05 | 启动开关注入：`Renderer::Init` 在 `GameSession::Init` 前调 `SetDemoNav/SetDemoUi/SetActiveIsland/SetStyleIndex/SetStartOnBoat`；`--start=boat` 在 `GameSession::Init` 把角色/船放到船位并切 `Sailing` 模式；日志打印 `mode` | ✅ 编译通过，待实机（`--island/--style` 仅记录，多岛加载待 P1） |
| V-06 | `MapBaker.cpp` 宽字符→窄日志路径改 `NarrowLogPath()` 消 `C4244`；`GameSession` 拒绝提示节流 `static s_rejectCooldown` → 成员 `m_rejectCooldown`；`Renderer` 的 `static s_prevMode` → 成员 `m_prevGameMode`；`tools/` 删除合并残留脚本/快照与 `__pycache__`，`tools/python/` 移出跟踪并加入 `.gitignore`（本机保留），旧 `.bat` 删除 | ✅ Release 编译 0 warning |

## 三·四、P0.5 漫游镜头进度（2026-12-27 19:25，`ROADMAP_V2.md` V-38~V-42）

| 项 | 改动 | 状态 |
|---|---|---|
| V-38 | 模式与输入分流：`GameSession` 加 `m_roam` / `RoamMode()` / `CanToggleRoam()` / `SetRoam(bool)` / `ToggleRoam()`（`Init`/`ResetToSavePoint` 清零；进入时 `PlayerController::Stop()` + `BoatController::Stop()` 清速度不滑行）；`GameInput::Poll(raw, mapOpen, roam)`（roam 态只输出 `roamTogglePressed`/`backPressed`，游玩动作全零）；`GameActions` 删 `toggleCameraPressed`、加 `roamTogglePressed`；`kRoamToggleVk = 0x09`（Tab）集中常量；交互键保持 `E` | ✅ 编译通过，待实机（Tab 进出 / 漫游键位只动相机 / 角色船计时不动） |
| V-39 | 相机接管：`Camera::EnterRoamFromFollow(target, followYaw, followPitch, followDist)`（沿用当前 Follow 支点/偏航/俯仰/视距，`kMinDistance` 45→3 m 避免进入后一滚轮跳 45 m）、`ResetRoamHome()`（R 回进入机位）、`ExitRoamToFollow()`（`m_follow*` 漫游期间不动 → 原位恢复不跳镜）；`UpdateOrbit` 加 `Q` 降 / `E` 升、`R→ResetRoamHome`、Shift 2.5×；`Renderer` 漫游时跳过 Follow 注入、移除 `C` 切相机、`R` 存档由 `GameSession` 分流（漫游态不触发） | ✅ 编译通过，待实机（无跳镜 / 漫游 R 不回存档 / 退出立即可控） |
| V-40 | HUD：`UiText` 加 `RoamBadge`（漫游镜头）/ `RoamKeys`（操作行）/ `HudCamRoam`（F1 面板：漫游 + 相机位置 x/y/z + 偏航/俯仰/距离）；`NavOverlay::Build(..., bool roam)` 漫游时清横幅/提示、跳过罗盘/箭头/提示/海图，只画顶部徽标 + 操作行（窄屏按屏宽等比缩字不溢出）；`Renderer::ComposeHudData` 漫游时面板显示漫游读数与漫游操作行，游玩态按键行同步 `TAB 漫游镜头` | ✅ 编译通过，中文点阵 201 字 ≤ 468（`island.log` 实测），待实机核对 720p/1080p/1440p 观感 |
| V-41 | 边界：`CanToggleRoam()` = 非海图打开且 `OnFoot/Sailing`（Transition 拒绝；后续开场/结算运镜与结算面板在 P2 并入此判定）；`Renderer::HandleBack()` Esc 三层（demo 海图 → 真实海图 → 漫游 → 退出）；`--demo-ui` 下假海图打开 / 漫游中忽略 M、demo 假时钟冻结；拖动状态在进入时（`m_dragging=false`）与漫游 Build（清 `m_pressValid/m_dragging`）重置；相机状态为 CPU 侧，F9 重建后保持 | ✅ 编译通过；启动冒烟（进程响应、日志正常）；**边界清单待实机手测** |
| V-42 | 文档按键同步：`README.md`（文首 / §1 / §3 / §4 游玩+漫游键位表 / §7）、`STATUS.md`（本篇）、`DEMO_SCRIPT.md`（补漫游镜头用法）、`WORKLOG.md`；HUD `UiText::HudKeyCam/HudKeyMisc` 与 `C` 移除一致；`C` 切换文案已从源码注释/文档清理 | ✅ |

> 实现取舍：漫游相机的键位（WASD/Shift/QE/拖拽/滚轮/R）由 `Camera::UpdateOrbit` 直接读原始 `Input`（与 Follow 的右键/滚轮读法一致）；`GameActions` 只新增 `roamTogglePressed`，不重复搬运相机轴。进入 / 退出为瞬时切换（`EnterRoamFromFollow` 与 `Follow` 状态完全对齐、退出原位恢复，无跳镜；0.2~0.25 s 平滑回位打磨未做）。

## 三·五、P1 世界运行时接线进度（2026-12-27 20:05，`ROADMAP_V2.md` V-07~V-11）

| 项 | 改动 | 状态 |
|---|---|---|
| V-07 | `Renderer.h/.cpp`：成员 `WorldRuntime m_world` + `m_worldReady`；`Init` 中 `LoadIsland(1)` → `worldSeed = Desc().seed`（20261224，与旧硬编码一致）生成地形/植被/道具 → `m_props.Place` 后 `BuildIslandCpu(&m_terrain)` → `m_props.SetupInteractables` → `m_gameSession.SetWorld(m_worldReady ? &m_world : nullptr)`；`PlayerController`/`BoatController` 新增 `SetWorld` + `GroundHeight/WaterBottomHeight`（有世界走 `QuerySurface`，无世界保留旧 `Terrain` 查询兜底）；`GameSession::Init` 优先用 ini `spawn/dock`（日志校验 `walkable` 与深度），不可用退回旧扫描 | ✅ 编译 0 warning；冒烟「P1/V-07 世界就绪：岛 1 seed=20261224 交互物=3 海图=已烘焙」「出生点取自岛数据：(-22,149) h=0.81 walkable=1 / 船 (-22,151.3) depth=1.08 / 朝岛心 2m·5m 均可走」 |
| V-08 | `Props`：`AppendInteractableMeshes`（程序化 `rock_block`/`stone_block`/`lantern_glow`）、`SetupInteractables`（石灯 `stone_lantern` + 发光块初始 scale 0、岩石、石块实例贴地放置）、`SyncInteractables`（每帧按 `InteractableSystem` 状态切换实例 scale/pos 并 `UploadInstances`）；`WorldRuntime::InteractableWorldPos/CollidesInteractable`（未碎岩石 r0.95、石灯 0.55、石块 0.70 含推后位置；Done 岩石不挡）；`PlayerController::Update` 步进前碰撞检测；修 `Props::Place()` 清 `hero` 实例（H-04 提前） | ✅ 编译 0 warning；冒烟「交互物实体 1_lantern_01 @(79,-7) / 1_rock_01 @(30,60) / 1_block_01 @(20,-50)」「道具 GPU 缓冲：28 件网格 / 31 实例」；**可见性与碰撞待实机** |
| V-09 | `Interactable.cpp`：`Trigger` 重写——Light → `SavePoint` + `InteractableChanged(param=0)`；Break → `InteractableChanged(param=1)`；Push → `InteractableChanged(param=2)`；解锁后续前置用 `param=3`；Break/Push 不再发 `Collected` | ✅ 编译通过；`--verify-route` 模拟交互链 PASS（light/break/push=1/1/1）；**横幅文案待实机** |
| V-10 | `Renderer::Frame`：`DrainWorldEvents` → `m_navEvents`（→ `NavOverlay::QueueEvents` + `Audio::PlayEvent`）；`GameSession::Update` 填全 `NavState`：`showCompass=true`、提示优先级（最近 Available 交互物 `LIGHT/BREAK/PUSH` > 步行 `BOARD` > 航行 `LAND`）、目标（步行→最近可用交互物，无则船；航行→岛心）、`objectiveIsland/Dist/Bearing`、`m_nav.map = m_world->Map()`、迷雾揭示（首帧/移动≥2m 半径 42m `RevealFog` + `MarkLandmarksDiscovered`）、开局 `IslandDiscovered` 事件；`viewYaw` 保持相机 `Forward` 换算 | ✅ 编译通过；冒烟显示地图已烘焙（512²/256²/4 地标）；**罗盘/横幅/`M` 海图/迷雾待实机** |
| V-11 | `GameSession::Update` 按 `E`：OnFoot 且 `m_world` 先 `NearestAvailable(x,z)` → `PlayerController::FaceToward` + `Trigger(idx,pose)`，成功则跳过上下船；`ResetToSavePoint`：`LastSavePoint` 有则回石灯旁（朝岛心 1.4 m 避让碰撞），否则出生点；差异：推石块 0.3 s 缓动/音效（**→ 2026-12-28 15:30 已补，见三·八**） | ✅ 编译通过；**点灯/击碎/推石块/`R` 待实机** |

> 实测发现并修复：**东岸旧 `dock(59.6,135.2)/spawn(60.6,133.5)` 一带全段 `QuerySurface::walkable=0`**（沙滩坡度 > 38°，`spawn` 本身 walkable=0、朝岛心 2 m 处 h 1.02→4.61），旧逻辑下角色出生即被坡度阻挡无法行走；改为西南缓滩 `spawn=(-22,149)`（h0.81 walkable）、`dock=(-22,151.3)`（depth1.08）、`boat_01` 地标同步迁移；`--verify-route` 陆地覆盖率 100%，离线 BFS（0.5 m 网格 walkable）从 spawn 可达山顶、3 交互物、4 地标。另：`PlaceAt` 船头改朝外海避免起步顶浅滩搁浅；Renderer 任何模式都用 `BoatPose` 更新船实例（否则步行态船留在 `Props::Place` 自动摆位）。**未做**：推石块缓动/音效、`m_saveX/Z` 与 `LastSavePoint` 双向同步（**→ 两者均已于 2026-12-28 15:30 补上，见三·八**）、多岛、收集物 `Collected`。

## 三·六、路线 B P0 批次一进度（2026-12-28 15:05，`B_后续工作计划.md` B-13 / B-12 / B-11）

| 项 | 改动 | 状态 |
|---|---|---|
| B-13 地标 kind 落库 | `IslandDesc.h/.cpp` 新增 `LandmarkKindToPinKind()`：`kind` 字符串 → `LandmarkPin.kind` 0~7（0 山顶 / 1 码头 / 2 石灯 / 3 木桥 / 4 泉水 / 5 瞭望台 / 6 洞穴 / 7 神社，顺序对齐 `NavOverlay.cpp` 的 `kLandmarkTags`），同义词归并（`dock·pier·harbor·boat` / `well·spring` / `lookout·lighthouse` / `shrine·torii`），未知/空 → `kLandmarkKindUnknown=8`（C 侧 `kind >= 8` 回退 `UiText::TagMark`「地标」）；`MapBaker` 图钉由 `0` 占位改为真实 `kind`，未知 kind 计数并 WARN；`DumpWorld` 逐钉打印 `kind` + 来源字符串；`IslandDesc::LogSummary` 增 `pinKind` 列；`island_01.ini` 头补 kind 取值说明 | ✅ Release 0 warning；`--dump-world --island 1` 图钉 `torii_01 kind=7 / well_01 kind=4 / bridge_01 kind=3 / boat_01 kind=1`，`--island 2` 图钉 `lighthouse_01 kind=5 / pier_01 kind=1 / shrine_02 kind=7 / boat_02 kind=1`；**海图标签实看未验证** |
| B-12 事件 `islandId` 去硬编码 + `ObjectiveChanged` 生产者 | `InteractableSystem` 新增 `SetIslandId(uint32_t)` / `IslandId()` 与成员 `m_islandId`（默认 1 兜底，越界钳 255 因 `WorldEvent.islandId` 是契约 `uint8_t`）；`PushEvent` 用注入值替换写死的 `1`；`WorldRuntime::BuildIslandCpu` 在 `Clear()` 后 `SetIslandId(m_desc.id)`；`Trigger` 末尾补 `ObjectiveChanged`（`param` = 触发后仍 `Available` 的数量，C 只按事件类型上屏） | ✅ Release 0 warning；`GameContract.h` 零改动；横幅「目标已更新」实看未验证 |
| B-11 登顶判定接线 | `IslandDesc` 新增 `summitRadius`（默认 10 m）/ `summitRequires`，`[route]` 解析 `summit_radius` / `summit_requires`（逗号分隔、去空白、空 = 只看位置，`summit_radius<=0` 记 ERROR）；`GameSession::Update` 新增 3.5 步：`OnFoot` 且未开图时每帧 `CheckSummit(pose, summit.x/z, summitRadius, summitRequires)`；`VerifyRoute` 新增第 9 项（半径为正 + 前置 id 必须存在）；两张 ini 补 `summit_radius = 8` 与三交互物 `summit_requires` | ✅ Release 0 warning；`--verify-route --island 1/2` 均 PASS（`登顶判定：山顶 … r=8.0 m，必经 3 个`）；临时探针 `SI_PROBE_SUMMIT=reach|done`（验证后已删除重编）实测：前置未完成传送到山顶 **0 次**触发、前置全完成 **恰好 1 次**；**真人整链未实机验证** |

> 本轮范围按约束收窄：**收集物 B-09 未动**、`NavState` 收集字段等契约 RFC、`GameContract.h` 未改；改动只在工作区（未提交/未推送）。取舍：`ObjectiveChanged` 只在交互完成时发，山顶只发 `SummitReached`（避免「登顶成功 → 目标已更新」连播）；`boat` 与 `pier` 都映射「码头」（C 标签表无「船位」）。

## 三·七、路线 B P0 批次二进度（2026-12-28 15:15，`B_后续工作计划.md` B-10 推块槽位与多档推进）

| 项 | 改动 | 状态 |
|---|---|---|
| B-10 数据：ini 槽位 + 每档距离 | `InteractableDesc` 新增 `hasTarget / targetX / targetZ / pushStep`（缺省 `kPushStepDefault = 1.6 m`）；`IslandDesc` 解析 `[interact.xx] target = x, z`（仅 `kind=push` 有效，其余/非法/与 `pos` 相距 < 0.5 m 均 WARN 忽略）与 `step`（必须为正），未知键白名单同步；`island_01.ini` `1_block_01` `target = 16.9, -44.9`、`island_02.ini` `2_block_01` `target = -24.4, -12.2`（均朝本岛山顶方向约 6 m / 4 档） | ✅ 两张 ini `--dump-world` 打印「槽位 (…) 行程 5.97/6.02 m / 每档 1.60 m（共 4 档）」 |
| B-10 状态机：多档推进 + 进槽位才 Done | `InteractableSystem` 新增 `m_pushDist` 与 `PushProgress/PushTotalDist/PushWorldPos/PushStepsLeft`；`Trigger` 对带槽位推块每按一次 `E` 只前进一档（末档钳到槽位），**未到位保持 `Available`** 且只发 `InteractableChanged(param=2)`（不刷「目标已更新」）；`total - after <= 0.01` 才转 `Done` 并走原有解锁/`ObjectiveChanged`，因此 `summit_requires` 只有进槽位才满足；`NearestAvailable` 与事件坐标改用石块**当前**位置（否则玩家能隔着 6 m 反复按 `E`）；`LogSummary` 多打槽位/档位行 | ✅ Release 0 warning；`--verify-route` 模拟链日志「推进 0.00 → 1.60 → 3.20 → 4.80 / 5.97 m（还差 3/2/1 档）→ 已进入槽位」 |
| B-10 接线：位置/朝向/可见性 | `WorldRuntime::InteractableWorldPos` 优先走 `PushWorldPos`（无槽位数据仍旧「Done 后沿岛心 1.6 m」兜底）；`Props::SyncInteractables` 对 push 不再只看状态位（`lastPushX/Z` 位置变化也重传实例，否则多档推进画面不动）；`GameSession` 的 `FaceToward` 改朝石块当前位置 | ✅ GUI 启动冒烟正常（`交互物实体 1_block_01 [3] @(20.0, -50.0) h=29.09`，无 ERROR） |
| B-10 校验：`--verify-route` 扩 4 项 | 模拟交互链改「反复触发直到收敛（≤64 轮）」；4b 推块 Done 后世界位置必须 = 槽位（±0.05 m）；10 槽位数据（岛域内 / 行程 0.5~24 m / 不泡水 / 沿途 1 m 抽样 100% 陆地）；11 整链模拟完成后 `summit_requires` 必须全部 `Done`（直接验证「进槽位才解锁登顶」） | ✅ `--island 1/2` 双 PASS（槽位 h=32.70 / 45.13，沿途陆地 100%，无 FAIL）；**真人连按 4 次 E 推块手感与登顶横幅未实机验证** |

> 取舍：**未做计划里的 0.3 s 缓动**（每档瞬时位移，靠逐档重传实例缓冲；缓动需 `WorldRuntime` 每帧 tick + `Props` 连续同步，留到 P2 串联时做）；推块每档发一次 `InteractableChanged(param=2)`，C 侧每档响一次 `BlockPushed`（横幅同文案 3 s 去重，不刷屏），节奏待实机确认；推行方向固定为「起点→槽位」直线，不做绕障。`GameContract.h` 零改动，B-09/多岛/风格包未动，本轮未提交。
> **→ 其中「0.3 s 缓动 + 音效」已由 15:30 的 B-10 收尾补上（见三·八）。**

## 三·八、路线 B B-10 收尾进度（2026-12-28 15:30，推块缓动 + 存档点双向同步）

| 项 | 改动 | 状态 |
|---|---|---|
| 推块每档 0.3 s 缓动 | `Interactable.h/.cpp`：新增 `kPushEaseDuration = 0.3f` 与逐档缓动状态（`m_pushVis/m_pushFrom/m_pushSegEnd/m_pushAnimT/m_pushAnim`）——`m_pushDist` 是**逻辑进度（已排队到哪一档）**、`m_pushVis` 是**视觉进度**，`PushWorldPos` 改用后者，因此渲染、碰撞、`NearestAvailable`、目标箭头全部跟缓动走；`Trigger` 只写逻辑进度并起一段缓动（起点 = 当前视觉位置，**缓动中再按 `E` 只排队下一档，视觉连续不跳档**）；新增 `Update(dt)` 用 smoothstep `k²(3-2k)` 逐档插值（一帧可跨多档），**每档落地把 `m_pushVis` 直接写成段终点**（不靠插值累积，槽位落点精确）；`GameSession::Update` 开头（玩法冻结前）每帧 tick，开图/漫游时已推出的那一档也会走完 | ✅ Release 0 warning；临时探针：按下瞬间位置不动 → 0.15 s 中间态 0.80 m → 0.30 s 精确 1.60 m；缓动中连按 3 次逐帧单调、60 fps 单帧位移 ≤ 0.133 m、最终精确 6.000 m 且 `Done` |
| 每档到位音效 | 落地那帧补 `InteractableChanged(param=2)`（C 的 `BlockPushed` 音效点；横幅同文案 3 s 去重不刷屏），最后一档落地由抽取出的 `CompleteInteraction()` 走 Done（含该档事件 + 解锁前置 + `ObjectiveChanged`）；Done 流程与 `Trigger` 共用，逻辑不重复 | ✅ 探针：4 档各 1 次 `param=2`、整链只 1 次 `ObjectiveChanged`；**音效听感待实机** |
| `E` 交互消费语义 | `GameSession` 命中交互物即 `handled = true`（原只在 `Trigger` 返回 true 时置位）——避免缓动中连按 `E` 掉进 `TryBoardOrLand` 记「上船拒绝」 | ✅ 编译通过 |
| `--verify-route` 兼容 | 模拟链每轮触发后 `sim.Update(kPushEaseDuration * 64)` 把缓动快进落地，否则「Done 后位置 = 槽位 ±0.05 m」会因石块还停在起点误报 | ✅ `--island 1/2` 双 PASS（逐档日志 `推进 0.00 → 1.60 …` → `到位 1.60 / 5.97 m` → `已进入槽位 (16.9,-44.9)`） |
| 存档点双向同步（G13） | `InteractableSystem` 新增 `SetSavePoint(x,z)`；`GameSession::ResetToSavePoint` 先同步再取坐标——`LastSavePoint` 有灯 → 灯位写进 `m_saveX/Z`；无灯 → 出生点写回交互系统。站位避让偏移改按「存档点是否与某盏石灯重合（<0.5 m）」判定，出生点存档不再被误加 1.4 m | ✅ 探针：点灯后 `LastSavePoint` = 灯位、`SetSavePoint` 反向写入生效；**`R` 手感待实机** |

> 取舍：缓动是表现层——`m_pushDist` 立刻前进，碰撞/提示跟视觉位置走，玩家贴着石块推会「走一步停一下」（未做玩家跟随）；音效点从「按下 `E` 那帧」改到「每档落地那帧」；`R` 仍不清 `m_pushDist`（石块位置只在 `BuildIslandCpu` 重建时归零）。`GameContract.h` 零改动，B-09/多岛/风格包未动，本轮未提交。

## 三·九、渲染线 P3 V-20 进度（2026-12-28 16:00，Poisson Disk 软阴影）

| 项 | 改动 | 状态 |
|---|---|---|
| 中心 0/1 判定 + 半影探针 | `StylizedLighting.hlsl::SampleShadow` 先采中心 1 个比较样本，再取 **8 个八边形探针**（半径 = 核半径 × `SI_SHADOW_PROBE_SCALE = 1.25`，探针环包住整盘）：9 个全亮 → `return 1.0`；全暗 → `return lerp(1,0,fade)`。完全受光/完全遮挡**不付 Poisson 代价**，且提前退出的结果与展开采样一致（不留硬阶梯） | ✅ 运行时 DXC 编译通过；半影外采样数与旧 3×3 相同（9 次比较） |
| 半影区 Poisson Disk + 每像素旋转 | 仅半影像素展开 **16 点 Poisson Disk**（`kPoissonDisk16`，`SI_SHADOW_POISSON_SAMPLES` 支持 8/12/16 取均匀子集）；整盘按 **interleaved gradient noise（`ShadowDiskAngle`，只读 `SV_Position.xy`，无时间项）** 旋转 → 无重复条带、相机静止不闪 | ✅ A/B 1080p 对比未见整屏阶梯/条带/噪点（详见 WORKLOG 16:00） |
| 核大小与纹素尺寸 | 核半径按级联递增 `SI_SHADOW_KERNEL_NEAR = 1.0` / `SI_SHADOW_KERNEL_FAR = 2.5` texel（1 级插值）× `shadowParams.z`；纹素尺寸改用 `shadowParams.w = 1/2048`（替掉写死的 2048）；保留 `normalOffset` / `bias` / 级联边缘淡出 / 阴影强度 | ✅ 常量缓冲布局不变（624 B，复用 z/w） |
| 调用点接线 | `Terrain.hlsl` / `Vegetation.hlsl` / `Prop.hlsl` 传 `input.position.xy`；**未动 `WaterPass` 根签名/描述符表**（V-25 另行协同） | ✅ Release 0 warning |
| 实测帧耗时（RTX 4060 Laptop / 1080p / 默认出生 Follow 静止 / Release / 120 帧均值） | 整帧 **2.28 ms**（旧 2.29）、TERRAIN 0.75（旧 0.74）、PROP 0.08（旧 0.07），SHADOW 0.12 / OUTLINE 0.28 / TAA 0.39~0.43 不变 | ✅ 远低于 4 ms 预算；探针 `SI_PROBE_PERF` 已删除并重编 |
| 数据侧回归 | `--dump-world --island 1 --verify-route` | ✅ exit 0、双 PASS（地标 4 个） |

> 取舍：只做 V-20，**V-21 级联混合 / V-22 PCSS / V-23·V-24 阴影色阶与色相 / V-25 水面接收阴影 / V-26 云影 / V-27 bias 调优均未开始**。沙盒取景被出生点物件遮挡且偏逆光，**阴影柔化观感（树冠/鸟居/岩石脚下）需用户实机确认**；本轮截图未归档（仅临时 A/B 对比）。可调参数集中在该文件顶部 4 个 `#define` + `shadowParams.z/w`。


## 三·十、击碎岩石碎石粒子（2026-12-28 16:45）

| 项 | 改动 | 状态 |
|---|---|---|
| 新增 Pass + 着色器 | `shaders/Debris.hlsl`（`VSChunk/PSChunk` 碎块：`SampleShadow` + `StylizedShade` + `ApplyFog`；`VSDust/PSDust` 尘土：相机朝向软圆 billboard、alpha 混合、Ramp 行 4 浅色）、`src/passes/DebrisPass.h/.cpp`（CPU 粒子池 + 2 个 PSO，根签名与 `PropPass` 一致，复用 `m_srvTableBase`） | ✅ 运行时 DXC 编译通过；HUD 出现「碎石」分项 |
| 粒子表现 | 每次击碎 **44 块 + 9 团**：八面体碎块（非均匀形状、轴角自转、0.32 恢复系数地面反弹、末尾 26% 缩小消失）；尘土（扩大 + 上浮 + 淡入淡出）；颜色走既有 Ramp（碎块 = `rock_block` 基色 0.52/0.50/0.47 + Cel 色阶，尘土 = Ramp 行 4 岩石渐变浅色端）；粒子池播完自清、**无粒子时不提交任何 Draw** | ✅ 实机截图可见碎块；连续探针下无累积/残留实例 |
| 可调参数 | `DebrisPass::Params` 常量：数量 44/9、初速 3.4 m/s、寿命 0.90 s、重力 9.4 m/s²、半尺寸 0.07~0.17 m、尘土 1.2 s / 0.55 m/s / 1.05 m；岛 ini 可加 `[fx.debris]`（`count/dust/speed/life/gravity/dust_life/dust_rise`）覆盖，启动日志打印生效值 | ✅ 缺省值即验收值；ini 段未写进资产（按约束不动数据文件） |
| 接线与既有逻辑 | `Props::SyncInteractables` 在 Break 转 Done 那一帧记 `m_pendingBreaks`（**岩石隐藏逻辑原样保留**）；`Renderer::Frame` 取走 → `SpawnBurst` + `Update(dt, terrain)`；渲染插在道具之后、全屏描边之前（新 Pass 4「DEBRIS」，OUTLINE~HUD 顺延 5~13）；`UiText` 加「碎石」标签、HUD 统计计入 | ✅ 日志 `[FX] 岩石击碎 @(30.0,34.6,60.0)：碎石 44 块 + 尘土 9 团`；`--dump-world/--verify-route` 双 PASS |
| 实测 | 用户实机走到 `1_rock_01` 按 `E` 触发；截图（1080p）可见碎块，整帧 GPU **2.10 ms**（连续探针叠加、接近满池），碎石分项 0.00 ms | ✅ 远低于 4 ms 预算；Release 全量重建 **0 warning** |

> 取舍：粒子不进 CSM 阴影贴图（0.9 s 瞬时效果，投影收益为零）；尘土不排序（alpha 0.46 交叠肉眼不可辨）；连续快速击碎时丢最旧粒子而非超池；当次截图取景在树荫 + 逆光，**阳光下的碎块明度 / 尘土浓淡需用户实机确认**。

## 三·十一、路线 B B-09 收集物数据与拾取（2026-12-28 17:05）

| 项 | 改动 | 状态 |
|---|---|---|
| 岛数据 | 两张 ini 各 8 个 `[collect.01] … [collect.08]`：`pos`（必需）/ `radius`（缺省 1.6 m）/ `name`（中文显示名）/ 可空 `id`（缺省节名）；岛 1 沿主线「出生点→山脊→推块→木桥」分布，岛 2 沿「渔村岸→山坡→神社」分布 | ✅ 16 节全部随构建同步到 `bin/assets/islands` |
| 解析 | `IslandDesc` 新增 `CollectibleDesc` 与 `collectibles`；非法 `pos` WARN 跳过、非正 `radius` WARN 用缺省、未知键白名单 `id/name/pos/radius`；`LogSummary` 打收集物数量 | ✅ `--dump-world` 逐点打印 `h/walkable`，越界即自检失败 |
| 拾取 | `WorldRuntime::TryCollect(x,z)`：进入未拾取点半径即置位 + `++m_collectedCount` + 推 `EventType::Collected`（`islandId` 走 `SetIslandId` 注入值、`id` = 下标、`param` = 拾取后总数）；已拾取点直接跳过；`DrainEvents` 合并收集事件队列与交互系统队列 | ✅ `GameSession::Update` 3.4 步驱动（`OnFoot` 且未开图），事件走既有 `DrainWorldEvents` → 横幅 / `Sfx::Collected` |
| 校验 | `--verify-route` 第 12 项：恰好 8 个 / 每点在岛域与岛半径内 / `height ≥ 0.2 m` 且 `walkable` / 两两拾取圆不重叠 / **整链模拟**（拷贝运行时从 spawn 每 1 m 采样走过去，真实 `TryCollect` 判定，8/8、`param` 1..8 连续、再走已拾取点不重复计数）/ 段间陆地覆盖率 ≥ 50% | ✅ 两岛均 PASS |
| 实测数据 | 岛 1 8 点 `h = 2.88 / 14.90 / 25.92 / 33.23 / 22.27 / 24.16 / 28.71 / 4.87`；岛 2 `h = 5.30 / 8.78 / 17.19 / 25.54 / 31.89 / 35.81 / 43.87 / 46.72` | ✅ 全部 `walkable=1`；`--dump-world --island 1/2 --verify-route` 双 PASS；Release 全量重建 0 warning |

> 取舍：本轮只做「数据 + 拾取」，~~没有可视小物件~~ **→ 已由 17:20 补齐，见三·十二**；拾取为自动触发（进半径即收，不按 `E`）；收集进度只在内存，`R` 重置不清、无落盘；`NavState` 未加收集字段（按约束不改契约，C 侧继续用 `Collected.param` 自计、切岛清零）；岛 2 仍只能 `--island 2` 单岛启动。

## 三·十二、收集物可视外观（2026-12-28 17:20）

| 项 | 改动 | 状态 |
|---|---|---|
| 新增 Pass | `src/passes/CollectiblePass.h/.cpp`：8 件程序化低模（**525 三角**）合并成一份静态 VB/IB（Create 时一次上传），实例数据每帧 **384 B** 写 `UploadArena`（不用 `Uploader`——它内部 flush GPU，逐件上传会每帧多次阻塞） | ✅ 运行时 DXC 编译通过；无新增 HLSL |
| 造型与配色 | ① 海玻璃＝不规则扁双锥（青绿、低粗糙度）② 贝壳＝7 肋扇形 + 铰链（米白/浅粉）③ 漂流木＝弯折原木 + 断枝（灰褐）④ 铃铛＝喇叭口 + 提手球 + 铃舌（HDR 金、微自发光）⑤ 御守＝红布袋 + 金边 + 顶结 ⑥ 小神像＝石身 + 红围兜 + 底座 ⑦ 旧铜钱＝14 边圆盘 + 两面方孔 + 面纹 ⑧ 海图碎片＝微翘羊皮纸 + 卷边 + 墨线 | ✅ 八件八种形状/颜色；按下标 0..7 与岛 1 的八个中文名一一对应 |
| 着色与描边 | 直接复用 `shaders/Prop.hlsl` 的 `VSMain/PSMain/VSOutline/PSOutline`（`StylizedShade` Ramp 行 0 Cel + CSM + 距离雾 + inverted-hull 墨线），根签名/输入布局与 `PropPass` 完全一致 | ✅ 与道具同源，风格统一；写主深度 → 也吃全屏墨线 |
| 悬浮与自转 | 位置 = 地形高度 + **0.95 m** + `sin(1.5t+相位)` 浮动 ±0.055 m；`yaw = 0.55t + 相位`（约 8.7 s 一圈），相位逐件错开；实例缩放 1.85~2.01、`outline = 1.15`、统一 0.05 自发光（铃铛 0.10）；0.55 m 时太贴草丛（草叶 0.45~0.60 m）已上调两次 | ✅ 远处也能看出「有东西」，不挡路（无碰撞） |
| 拾取与闪屑 | 拾取当帧起 **0.22 s 缩没**（`smoothstep` 1→0 + 上浮 0.30 m），<2% 后不再提交 Draw；同时 `DebrisPass::SpawnPickupBurst` **复用碎石池**放 12 颗 HDR 暖金小碎晶（0.28~0.46 s），寿命末尾缩到 0 回收 | ✅ 实机日志 `[FX] 收集物拾取 @(...)：金色闪屑 12 颗`；无残留实例 |
| 接线与统计 | `Renderer` 成员 + Create/Destroy；`Frame` 在 `SyncInteractables` 之后 Update 并取拾取点播闪屑；渲染插在 **PropPass 之后、碎石 Pass 之前**（沿用计时槽 3「PROP」，**不新增 Pass、不重排 HUD**）；HUD 三角/DC 计入（拾取后自动减少） | ✅ 整帧 GPU **2.07~2.34 ms**（改前 2.10 ms，噪声内） |
| 回归 | `--dump-world --island 1/2 --verify-route`、Release 全量重建 | ✅ 双 PASS、**0 warning**；`GameContract.h` 零改动 |

> 取舍：收集物**不进 CSM 阴影贴图**（悬浮小物件投影收益极低）；闪屑只复用金色小碎晶（HUD 有 bloom 加成），没用尘土团（色板是岩石浅色端）；缩没是纯表现（数据在进半径当帧即已拾取）；岛 2 的 8 个渔村风物名字与造型不逐一对应（仍按八种形状/颜色区分），若后续调整收集点顺序需同步 `BuildShape` 下标或改成按 name 匹配。

## 三·十三、P2 主干 V-12 + V-13（2026-12-28 18:50，GameFlow 七阶段 + `--flow-sim` + 顶部目标引导行）

| 项 | 改动 | 状态 |
|---|---|---|
| 状态机（V-12） | 新增 `src/gameplay/GameFlow.h/.cpp`（纯逻辑、不碰 GPU）：`FlowStage { Intro, ToLantern, ToRock, ToBlock, ToSummit, Cleared, Epilogue }`，阶段只前进、一帧可跨多级、缺类交互物自动跳过 | ✅ 触发条件：`Intro` 停 `kFlowIntroSeconds`=2.5 s → 石灯全 `Done` → 岩石全 `Done` → 石块进槽位 `Done` → `summitReached`（`CheckSummit`）→ `onBoat` |
| 目标点 | `Objective(x,z)`：石灯 → 岩石 → 石块（走 `PushWorldPos` 跟当前位置）→ 山顶鸟居 → 码头；`Elapsed()` 记开场到登顶用时（`Cleared` 后冻结，留给 V-15），`StageSeconds()` 给开场计时 | ✅ 阶段变化发既有 `ObjectiveChanged`（`param` = 新阶段下标），并入 `GameSession` 事件队列 → 横幅/音效 |
| 接线 | `GameSession` 持 `GameFlow m_flow`（`Init` 用岛数据 `summit / summit_radius / dock` 初始化，`Update` 3.6 步推进、开图冻结、漫游已提前 return）；**删掉旧「最近可用交互物 / 船 / 岛心」目标占位**，`NavState.objectiveX/Z` 改由阶段给出 | ✅ `e` 交互、收集、登顶判定链路全部未动；未加载岛时退回船位兜底 |
| 引导行（V-13） | `UiText` 新增 `ObjectivePrefix` + **7 条**文案（登岛 / 点亮石灯 / 击碎挡路的岩石 / 把石块推到石座凹槽 / 登上山顶的鸟居 / 第一关通关 / 乘船离岛）；`NavOverlay::Build` 新增 `objectiveText` 参数，`BuildObjectiveLine` 排在「航向 / 目标距离」两行之下（34+7+19+19+6 → 32 s 高深底金线小条），窄屏按 `W-140s` 缩字；`BuildBanners::topBase` 有目标行时再让 36 s | ✅ 1080p 实机核对：目标行位于罗盘读数下方、不压横幅位；720p/1440p 按 `s = min(W/1920, H/1080)` 等比核对（本机窗口未能真正改尺寸，未取图） |
| 离线模拟 | `--flow-sim`（`main.cpp`，与 `--dump-world` 同一加载路径，不建窗口/GPU）+ `ParseIslandArg()` 抽取；`RunFlowSim` 拷贝运行时走「开场 → 点灯 → 击碎 → 推 4 档 → 登顶 → 上船离岛」，逐项 PASS/FAIL | ✅ 岛 1 / 岛 2 均 `--flow-sim 结果: PASS`（25 项，含目标点与交互物当前位置一致、事件 param 1..6 连续、终态 30 帧不回退） |
| 回归 | Release 全量重建、`--dump-world --island 1/2 --verify-route`、GUI 冒烟 | ✅ 0 warning / 0 error；双岛双 PASS；窗口正常、日志无 ERROR、整帧 GPU 3.18~3.27 ms（出生点近景 + F1 展开取景）；`GameContract.h` 零改动 |

> 取舍：**V-14 开场运镜 / V-15 登顶结算 / V-19 重开复位按用户要求本轮不做**——`Intro` 固定停 2.5 s 只出一条目标文案；`Cleared` 只把文案换成「第一关通关」、没有环绕镜头与面板；`Cleared→Epilogue` 暂以上船触发（V-15 落地后应改由「关闭结算面板」驱动）；`GameFlow` 暂无 `Reset()`，阶段不可回退、`R` 仍只复位位置。**未实机跑完整条主线**验证「目标行 / 罗盘菱形 / 屏外箭头 / 海图目标」四者同步，交用户验收。
>
> 补记（19:22）：V-14 / V-15 已补齐，见三·十四；`Cleared→Epilogue` 保持「上船」触发不变（结算面板只做展示，不改阶段机）。

## 三·十四、P2 主干 V-14 + V-15（2026-12-28 19:22，开场运镜 + 登顶结算）

| 项 | 实现 | 验证 |
|---|---|---|
| 开场时长与跳过 | `GameFlow::kFlowIntroSeconds` 2.5 → **3.0 s**（与运镜同源）；新增 `SkipIntro()`（把开场计时补满 → 下一次 `Update` 推进到 `TO_LANTERN`）与 `IntroProgress()`（0→1）；`Input::AnyPressed()` 新增（任意键 / 鼠标键 / 滚轮） | 跳过日志 `[V-14] 开场运镜跳过（任意键）…` 与 `流程阶段 → TO_LANTERN` **同一毫秒**同帧出现 → 跳过不额外耗帧、不改变阶段判定 |
| 开场冻结 | `GameSession::Update` 在 `Intro` 阶段提前返回：只推进 `timeSeconds` 与流程计时（含 `Elapsed()`），**不接收移动 / 交互 / 海图 / 漫游**（`CanToggleRoam` 也挡 `CineBusy()`），离开 Intro 那一帧把 `nav.viewYaw` 换回角色朝向 | 实机跳过时按 `W` 只跳开场、不产生位移；跳过后的第一帧 WASD 方向正确 |
| 演出机位（相机） | `Camera` 新增 `SetCinematicOrbit(target,yaw,pitch,dist)` / `EndCinematic()` / `FollowPose(eye,target)`；`Renderer::ComputeCinePose()` 为**纯函数**（读流程状态 + 当前 Follow 机位），`ApplyCinePose()` 把 eye/target 换算成轨道参数——**与 Follow/漫游共用同一套 View 数学**，演出期间跳过 `Camera::Update`（不吃输入），结束边沿 `EndCinematic()` 拨回 Follow | 运镜终点 = `FollowPose()` → 收束无跳镜；开场期间鼠标不会转镜头（跳过前后各截图对比） |
| 开场画面 | 起点 = 出生点沿「岛心 → 出生点」外向 46 m、抬高 30 m 的**海面上空**，终点 = Follow 机位；eye/target 双 smoothstep（target 提前 1.25 倍到位）；前 0.9 s（进度 30%）全屏黑场淡入；底部字幕条「神社之岛 - 第一关 登岛 / WASD 移动 / E 交互 / Tab 漫游镜头 / 任意键 跳过」（`UiText` 3 条，深底 + 金线，跳过硬提示呼吸） | 实机截图：早期镜头在远海高处俯看全岛与角色、字幕可读、**罗盘/目标行/[E] 提示全部隐藏**；2.6 s 时已推到角色背后 |
| 登顶结算 | `GameSession` 新增 `CineKind { None, Result, ResultReturn }` + `kResultOrbitSeconds=3.6` / `kResultPanelDelay=1.1` / `kResultReturnSeconds=0.55`；`stageChanged → Cleared` 那一帧进 `Result`（`m_resultEntered` 保证只进一次、玩家/船 `Stop()`）；`Result` 期间冻结玩法，面板可见后按 `E` → `ResultReturn`（**收束计时从关闭那一刻起算**）→ `None` | 日志 `[V-15] 结算面板关闭（E）…` → `[V-15] 结算结束：回到可控…` **间隔 0.552 s**（恒为 0.55 s，与面板开了多久无关） |
| 结算画面 | 环绕：从当前 Follow yaw 起扫 **2.1 rad ≈120°/3.6 s**，target 平滑移到角色胸口、距离 6→8.6 m、俯角→0.34；面板关闭后 0.55 s 内插值回 Follow 机位。`NavOverlay` 新增 `FlowUi` 结构 + `BuildIntro` / `BuildResult` / `BuildFade`：**金色横幅「第一关通关」**（四边金线 + 4 s 粗金条）+ 结算面板（用时 `%02u 分 %04.1f 秒` / 收集 `x / 8` / 石灯 已点亮·未点亮 / `[E] 关闭 - 之后可上船离岛`） | 实机截图：横幅与面板排版正常、数据取自 `GameFlow::Elapsed()` 与 `WorldRuntime::CollectedCount()`（0.7 s / 0 8 / 未点亮，与当时状态一致）；按 `E` 后横幅与面板消失、罗盘与「当前目标」行恢复 |
| 阶段机 | 结算只做展示，不动 `FlowStage`：结束后仍是 `Cleared`，走到码头按 `E` 上船仍由原逻辑进 `Epilogue`「乘船离岛」；`m_resultEntered` 防重复触发 | `--flow-sim --island 1/2` 仍双 PASS（七阶段链与 25 项断言未受影响） |

> 取舍 / 边界：① 收束与环绕用「纯函数 + 流程时钟」而不是补间对象，任何时刻丢帧/长面板停留都不会跳镜；② 结算面板弹出期间仍**允许 `E` 关闭**，其余按键一律无效（玩法已冻结），`Esc` 语义沿用既有退出；③ 登顶一瞬的既有「登顶成功」横幅在演出期间被隐藏（金色横幅已承担同义反馈），音频照旧；④ 出生点船帆/近景遮挡属既有取景问题（B 数据里码头距出生点 2.3 m），本轮不动；⑤ V-19 重开复位另做，`GameFlow` 仍无 `Reset()`。

## 三·十五、P2 V-19 重开与状态复位（2026-12-28 19:50）

| 项 | 实现 | 验证 |
|---|---|---|
| 流程复位 | `GameFlow::Reset()`：`m_stage = Intro`、`m_stageSeconds = 0`、`m_elapsed = 0`、`m_events.clear()`；`m_islandId` / 山顶 / 码头参数与绑定保持不变 | `--flow-sim`：重开后 `Stage()==Intro`、`Elapsed()==0`、`StageSeconds()==0`、`IntroActive()` |
| 世界复位 | `WorldRuntime::ResetLevel()`：`InteractableSystem::Reset()`（无前置 `Available` / 有前置 `Locked`、推块行程与缓动全归零、`SummitReached` 清除、存档点清除、挂起事件丢弃）+ 收集掩码/计数/事件清零 + `MapBaker::ResetExploration()`（迷雾全 0、地标 `discovered` 全 0）；地形 / 植被 / 道具 / 海图底图不重建 | `--flow-sim`：交互物状态回初始、石块距起点 < 0.01 m、收集 0/8、`LastSavePoint()==false`、迷雾与地标回初始；重开后 8 个收集点可再次全拾取 |
| 会话复位 | `GameSession::RestartLevel(terrain)`：世界复位 → 流程复位 → 角色回出生点（`m_spawnX/Z`，新增成员；`m_saveX/Z` 会被石灯改写，不能当出生点）→ 面向岛心 → 船回出生水域 → 模式/过渡/海图/漫游/冷却清空 → 结算演出（`CineKind`/`m_resultEntered`）清零 → `m_revealInit=false`；置 `m_teleported`（作废 TAA）、`m_sceneReset`（相机回角色背后）、`m_levelRestart` | 代码链审查 + 离线 `--flow-sim`；实机按 `R` 后日志出现 `[V-19] 关卡重开…`，下一帧进开场运镜 |
| 触发键 | 结算面板可见时 `R` → 重开（`E` 仍是关闭面板）；面板关闭后 / 上船进 `Epilogue` 后按 `R` → 重开（`m_flow.Cleared()`）；**未通关时 `R` 仍是 A-07 回存档点**；漫游态 `R` 仍是相机复位 | `GameInput` 未改（`resetPressed` 仅在未开图时输出），分支在 `GameSession::Update` |
| 渲染复位 | `Renderer` 每帧 `ConsumeLevelRestart()` → `CollectiblePass::Reset()`（清空可视条目，下一帧按世界数据重建，已拾取缩没状态消失）；交互物实例由既有 `Props::SyncInteractables` 按状态自动回位（灯罩缩为 0 / 岩石 scale 回 1.5 / 石块位置回起点） | 代码链审查；实机重开后石灯灭、岩石重现、石块回起点、8 个收集物复现 |
| UI | `UiText::ResultClose` → 「`[E]` 关闭 - `[R]` 重新开始本关」；`HudKeyCam` 的 `R` 说明补「（通关后重开）」 | 结算面板排版沿用 `BuildResult`（520 s 宽，文字不溢出） |
| 出生取景修复 | `island_01.ini`（`assets/` 与 `bin/assets/` 同步）`spawn = -22.0, 149.0` → **`-22.0, 143.0`**，`dock` 不变；实测新出生点 `h=3.08 walkable=1`，距码头 8.30 m；Follow 机位（背后 6 m）落在船帆内侧、船体在镜头后方 | `--dump-world --island 1 --verify-route`：出生点/码头地形读数 + 取景断言 PASS；岛 2 距码头 18.99 m 同样 PASS |
| 船体包围盒断言 | `WorldRuntime.cpp` 新增小船烘焙包围盒常量（`tools/bake_props.py build_boat` 局部 X -2.74..2.62 / Z -1.12..1.12 × `Props::Place` scale 1.55 → 外接圆 4.50 m），`VerifyRoute` 断言 `dist(spawn,dock) > 4.50 + kPlayerRadius(0.35)` | 岛 1：8.30 m PASS（旧数据 2.30 m 会 FAIL，正好覆盖本次取景 bug）；岛 2：18.99 m PASS |
| 兼容 / 约束 | `GameContract.h` **零改动**；`Interactable` 只加方法、`MapBaker` 只加方法；`main.cpp` 的 B-05 日志改为「ini spawn 与沙滩候选相差 x m（ini 为准）」 | Release **全量重建**（`/t:Rebuild`）exit 0、**0 warning / 0 error** |

> 取舍 / 边界：① `R` 在「未通关」与「已通关」下语义不同（回存档点 / 重开本关），以 `GameFlow::Cleared()` 分流，HUD 与结算面板都写明；② 重开保留地形/植被/道具/海图底图，只清进度，避免一次重开几秒级重建；③ 出生点后撤 6 m 后，出生瞬间不再位于 `kBoardRadius`（2.6 m）内，需沿滩走到船边按 `E`（`Epilogue` 目标本就指向码头，流程不受影响）；④ 结算演出期间按 `R` 直接重开，`E` 仍是关闭；⑤ 重开时若正处于推块缓动，缓动被丢弃、石块直接回起点（不会残留半档）。

## 三·十六、P2 V-17 补完：落水 / 越界 / 掉出世界 → 回当前存档点（2026-12-28 20:35）

**范围**：`R` 回存档点已通；本轮补「落水 / 走出关卡边界 / 掉出世界 → 短表现 → 回当前存档点」，与 `R` **共用同一套坐标**，不新增第二份存档状态；可选 `save.ini` 落盘仍不做。`GameContract.h` 零改动。

| 项 | 实现 | 验证 |
|---|---|---|
| 判定（纯逻辑） | `src/gameplay/FallRespawn.h` 新增 `FallGuard`：水深滞回 **0.65 m 入 / 0.40 m 出** + 连续 **0.35 s** 才判定 + 重生后 **0.8 s** 豁免；`Void > Bounds > Water` | `--flow-sim` 7 条断言：岸边 0.35~0.60 m 波动不触发、1.10 m 持续 0.35 s 触发 WATER、豁免期不重复触发、越界 BOUNDS、掉出世界 VOID 且优先于 BOUNDS |
| 存档坐标（唯一一份） | `ResolveSaveStandPos()` 从 `GameSession` 抽出：灯亮 → 灯位权威；未亮 → 出生点权威并回写；站位避让石灯 **1.4 m**。`ResetToSavePoint(terrain, cause)` 与落水重生都走它 | `--flow-sim`：重生目标 = `LastSavePoint`，站位 = 灯位朝岛心 1.4 m；GUI：点灯后落水回 `(-19.8, 132.6)`，与按 `R` 完全一致 |
| 会话接线 | `CineKind::Respawn` + 0.55 s 表现；步行态用 `QuerySurface().depth` + 岛域边界（`worldSize/2 - 1 m`）+ `y < 海平面 - 30` / 非有限值判定；驾船/过渡/开图不累计；结束后 `ResetToSavePoint` 并进入豁免 | GUI 日志：`[V-17] WATER` → 0.552 s 后 `[A-07] 存档点复位（V-17 落水重生 / 生…）` → `[V-17] 重生完成` |
| 入水可达性 | `PlayerController` 原规则（坡度 >38° / 水深 >0.8 m 禁行）让岸线永远走不进去；新增 `waterEntry` 只放行「朝下走进水、单步落差 ≤2 m」，其余阻挡不变 | GUI：从出生点按住 `S` 可直接走进海里并触发；盖住「落水在实机不可达」的问题 |
| 表现 | `Renderer::ComputeCinePose` 增加 Respawn 分支（Follow 机位 + `(1-p)²` 衰减轻晃）；hero 实例 Y 加 `RespawnSink()`（`-0.90 m × p²`） | GUI `PrintWindow` 截图确认表现期间镜头/角色偏离，结束后回 Follow；无残留偏移 |
| 构建 / 范围 | `StylizedIsland.vcxproj` 登记新头；`GameContract.h` 零改动；改动留工作区、未提交 | Release **全量重建** exit 0、**0 warning / 0 error**；`TEMP-DEBUG` 残留 grep 0 |

> 取舍 / 边界：① 越界 / 掉出世界在正常地形不可达（岛缘是深水、`HeightAt` 会 clamp），作为安全网保留并由离线断言覆盖；实机可复现的是落水。② 只放行「朝下、单步 ≤2 m」入水，大于 2 m 的落崖仍阻挡，不做真实坠落物理。③ 表现只有下沉 + 轻晃，无水花/音效。④ 可选 `save.ini` 未做，存档仍在内存态。

## 三·十七、P3 V-21 级联混合 + 级联配置评估（2026-12-28 21:10，默认 3 级 × 2048² + 混合 0.12）

**做了什么**：`shaders/common/StylizedLighting.hlsl` 把 `SampleShadow` 拆成 **`SampleCascade`（单级 V-20 三段式原样搬入）+ `SampleShadow`（选级 + 交界混合）**；`viewDist` 落在**本级远端 12%（`SI_CASCADE_BLEND`）**区间内时再采一次下一级并按距离 `lerp`。混合带**完全落在本级范围内**：带首权重 0（与本级一致）、到 split 时权重 1（与下一级一致），越过 split 换级后权重归 0 → 两端都连续，不会在带首/带尾留新硬边；最后一级没有更粗的级联可混，直接返回。选级改为按 `shadowParams.x`（级联数）驱动、上限 `SI_MAX_CASCADES`，级联远距离统一走 `CascadeSplit(i)`（`cascadeSplits.x/y/z/w`）。`ShadowPass::Update` 的级联距离从三条写死的 `clamp` 改成 **`kSplitRatios[]` + `kSplitFarLimit[]` 两张表 + 循环**，3 级/4 级只改表。

**实测（临时 `--bench-shadow` 探针：固定机位 + 4 s 暖机后 300 帧 GPU 中位数；探针验证后整段删除并全量重编）**：

| 配置 | 近景整帧 / SHADOW | 远景整帧 / SHADOW | 阴影图显存 |
|---|---|---|---|
| **A 3 级 × 2048² + 混合 0.12（默认）** | **2.19 / 0.186 ms** | **2.50 / 0.212 ms** | 50 MB |
| B 3 级 × 2048² 无混合（对照） | 2.20 / 0.187 ms | 2.49 / 0.210 ms | 50 MB |
| C 3 级 × 4096² + 混合 0.12 | 2.56 / 0.524 ms | 2.77 / 0.481 ms | 201 MB |
| D 4 级 × 2048² + 混合 0.12 | 2.28 / 0.236 ms | 2.56 / 0.268 ms | 50 MB |

**交界观感**：A vs B 的逐像素差集中在**一条横贯画面的弧形带**（`docs/screenshots/V21_diff_blendband.png`，max 181 / 5.65% 像素差 >16，带外全黑）——接缝被抹成 12% 距离的连续过渡；A vs C（4096²）在近景裁剪放大与全岛俯瞰里**看不出差别**（阴影软硬由 Poisson 核 + Cel 色阶主导，不是纹素密度）；A vs D（4 级）同样看不出近处更清晰，但**远级覆盖出现肉眼可见变化**（山顶外坡亮暗不同），需配 V-27 另调 split/bias。

**结论**：默认保留 **3 级 × 2048² + `SI_CASCADE_BLEND = 0.12`**。4096² 要 +0.27~0.37 ms 与 +150 MB 换一个看不出的差别；4 级要付常量缓冲布局变更（624→688 B）与新一轮调参，本轮都不划算。两个候选保留「一行可切」：`ShadowPass::kSize` / `FrameConstants.h::kMaxCascades`（同时改 `SharedTypes.h::SI_MAX_CASCADES` 与两张 split 表）、`SI_CASCADE_BLEND` 置 0 即退回 V-20 硬切换。

**验证**：Release `MSBuild /t:Rebuild` **0 warning / 0 error**；`--flow-sim --island 1` exit 0；`--dump-world --island 1 --verify-route` exit 0 且 `结果: PASS（地标 4 个）` / `PASS`。未动 `WaterPass` 根签名（V-25 另行协同），`GameContract.h` 零改动，改动留在工作区未提交/未推送。

> 取舍：混合带宽度按「交界前 10~15%」取中间值 0.12，带内像素多付一次完整单级采样（含半影 Poisson）；只解决「软硬突变」，**200 m 外阴影本身仍会被 Poisson 核 + 低纹素密度糊平**（全岛俯瞰树影很淡），那属于 4096²/4 级或 V-22 PCSS 的取舍范围，本轮按评估结论不动。归档截图见 `docs/screenshots/V21_*`。

## 三·十八、P3 V-23 + V-24 三级阴影色阶 + 阴影色相/交界暖色带（2026-12-28 21:40）

**做了什么**：① **V-23**——Ramp **行 0 从「灰度三阶」改成「一像素三级」**：R 亮部（原三档，逐字节不变）、G 阴影部（CSM 影内两档转折）、B 闭塞暗部（背光 + 被遮挡才走），三通道各自 `SoftStep` 独立成阶；行 0 原来只有一个通道在用，**不扩 Ramp 行、不改其他 Pass 的行号、不多一次采样**。参数集中在 `StylePack::CelRamp`（`shrine` 即默认值）。`StylizedShade` 里直射项仍走 `tier.r * sun * shadow`（**shadow 保持连续乘积 → V-20 软边、V-21 级联混合不被量化**），环境光拆「亮部一套（与原式逐字相同）+ 阴影侧一套（冷色相 × 分档）」，按 `shadowMix = 1 - shadow` 连续插值；`occMask = shadowMix * (1 - smoothstep(0.24, 0.56, hl))` 只让「影子里且明显背光」的像素滑向闭塞暗部。② **V-24**——阴影色相往 `SI_SHADOW_TINT` 偏 0.35（`SI_SHADOW_HUE_SHIFT`）；明暗交界 `|hl-0.40| < 0.14` 内乘 `SI_TERM_WARM (1.10,1.02,0.92)`，**只乘直射项**所以只在太阳侧、阴影侧一点不提亮；Rim 乘 `lerp(0.35, 1, shadow)`（高光块本就乘 shadow）。

| 项 | 实现 | 验证 |
|---|---|---|
| Ramp 三级（V-23） | `RampBaker.cpp` case 0 三通道：R `0.34 + 0.30@0.36 + 0.28@0.66 + 0.08@0.93`；G `0.64 + 0.24@0.40 + 0.12@0.72`；B `0.40 + 0.14@0.50 + 0.08@0.82`（soft 0.035~0.060） | 亮部通道与改前逐字节一致；Ramp 尺寸/行数不变（256×8） |
| 合成与连续混合 | 直射 `albedo * tier.r * sun * shadow * termTint`；环境光 `lerp(ambientLit, ambientTier, 1-shadow)`；`ambientLit` 与原式完全等价 | 同二进制连跑逐像素一致（mean 0.23）；软影边界仍是渐变，无新硬边 |
| 色相与暖带（V-24） | `SI_SHADOW_HUE_SHIFT 0.35` / `SI_OCCLUSION_TINT (0.33,0.40,0.68)` / `SI_TERM_POS 0.40` / `SI_TERM_WIDTH 0.14` / `SI_TERM_WARM (1.10,1.02,0.92)` / `SI_RIM_IN_SHADOW 0.35`（全在 `StylizedLighting.hlsl` 顶部，紧跟 V-20/V-21 参数区） | 按「改前亮度」分桶：亮部 23.4% 像素 **−0.4%**、B/R 不变；中间 −14%、阴影 **−21%**、暗部 **−40%**，B/R 分别 +3% / +8% / +10%（越暗越冷） |
| 不破坏既有 | `shadow` 未参与任何阈值化；`SampleShadow` / `SampleCascade` 一行未改 | 阴影 Pass 0.10 → 0.10 ms；级联混合 `SI_CASCADE_BLEND` 与 Poisson 参数原样 |
| 实测帧耗时 | 整帧 **1.80 → 2.23 ms**（同机状态背靠背）；地形 0.76→0.78、植被 0.16→0.15、天空 0.09→0.09 | 仍远低于 4 ms；增量几乎全记在「抗锯齿」槽（0.09→0.52），`T` 关 TAA 后整帧仍 2.21 ms。**→ 2026-12-28 V-27 用 `--bench-sweep` 定案：这是 vsync（呈现空闲）造成的时钟态/时间戳测量伪影，不是色阶 ALU、也不是读带宽**——`vsync=0` 时 TAA 槽 16 种组合恒 0.087 ms 且与 `T` 无关、换「以天空为主」机位也不变；`vsync=1` 时同一内容立刻抬到 0.35~0.48 ms 且仍与 `T` 无关 |
| 回归 | Release `/t:Rebuild`、`--flow-sim --island 1`、`--dump-world --island 1 --verify-route` | **0 warning / 0 error**；flow-sim PASS；dump-world PASS（地标 4 个）+ verify-route PASS |
| 约束 | `GameContract.h` 零改动；`WaterPass` 根签名/描述符未动（V-25 另行协同）；改动留工作区未提交 | git 状态未动（本机 git 不在 PATH） |

**归档截图**（`docs/screenshots/`，同机位 1920×1080、`F1` 收起面板）：`V23V24_before_default.png`、`V23V24_after_default.png`、`V23V24_diff_default.png`（8× 增益，差异只在树冠投影区与影子里背光坡）、`V23V24_before_crop2x.png` / `V23V24_after_crop2x.png`（树下阴影 2 倍裁剪）。

> 取舍：① **单行三通道**而不扩行/加表——扩 Ramp 高度会连带改 `Water.hlsl` 的行除数与其他 Pass 行号，收益只是「三级各自带独立色相」，留给以后与 V-25 一起做；② 闭塞暗部只由「CSM 遮挡 × 朝向」驱动，**SSAO / 接触影仍未并进 `StylizedShade`**（需要额外 AO 通道与根签名改动），「三者视觉统一」目前靠统一冷色相 + 统一抬升做到，真正合成同一套「受光量」属 V-31；③ 暖色带挂在 **N·L 交界**而不是 CSM 投影边界（投影半影只有 2~4 px，挂那儿易成描边/光晕，且在 V-20 抖动半影里会闪）；④ 默认出生机位阴影占比小，**逆光/近景/鸟居投影的观感待用户实机确认**。

## 三·十九、P3 V-25 水面接收阴影（2026-12-28 21:55）

**做了什么**：`Water.hlsl` 加 `#include "common/StylizedLighting.hlsl"`，**直接复用** `SampleShadow`（V-20 半影 Poisson + 每像素旋转、V-21 级联交界混合），水面不再是一块「不接影的蓝板」。采样点 = 水面交点 `float3(P.x, 0.02f, P.z)`、法线固定 `float3(0,1,0)`；`viewDist` 超出级联覆盖时 `uv` 越界返回全亮（与地形一致）。直射高光 `spec *= shadowVis`，水体 / 泡沫 / 格网 / 反射在泡沫混合之后统一乘 `lerp(1, SI_WATER_SHADOW_TINT, (1-shadowVis)×SI_WATER_SHADOW_STRENGTH)`，**只乘颜色、`alpha` 与反射 / 透明混合链一行未改**。`WaterPass` 根签名补 `s1` 比较采样器（与 `TerrainPass` 逐字段一致），阴影数组 `t2` 与 `lightViewProj / shadowParams / cascadeSplits` 都是水面本来就在用的资源 / 常量。

| 项 | 实现 | 验证 |
|---|---|---|
| 阴影采样 | `SampleShadow(float3(P.x,0.02f,P.z), up, input.position.xy)`；固定 up 法线 → `bias / normalOffset` 是常数，不随波浪动画抖 | 与地形 / 植被 / 道具同一函数 → V-20 软边、V-21 交界混合逐像素同源，不新增硬边 |
| 影内色调 | `SI_WATER_SHADOW_STRENGTH 0.75` / `SI_WATER_SHADOW_TINT (0.62,0.76,0.95)`：影内亮度约 −20%（对齐 V-23 地形阴影 −21%），只压 R/G、B 略保 → 冷而不灰 | 泡沫 / 格网 / 反射一起走冷调，影内浪尖不残留亮块 |
| 透明与反射 | 只乘颜色，`alpha` 计算式（`lerp(0.30, 0.985, depth/5.5)` + 白沫强制不透明）与菲涅尔 / 天空反射 / 雾的顺序完全未改 | 浅水透明度与海天反射比例与 V-24 版一致 |
| 根签名 / 描述符 | `WaterPass.cpp` 只加 `AddStaticSampler(1, COMPARISON_MIN_MAG_LINEAR_MIP_POINT, CLAMP, PIXEL, 0, LESS_EQUAL)`；`t2` 本就在共用的 4 张连续 SRV 表；无新描述符槽、无新 CB 字段（`PerFrameConstants` 仍 624 B） | 运行时 DXC + PSO 创建成功（水面 Pass 就绪日志带「V-25 阴影」） |
| 路线 A 影响 | `b1` 航迹常量（24 点 / 0.12 s / 2.5 s / 三帧环形槽位）、`waterFx` 船体泡沫环、深度分层 / 泡沫 / 菲涅尔 / 反射 / 雾的算法与顺序、根参数编号 `0=b0 / 1=b1 / 2=SRV` 全部未动 | 航迹宽度 / 寿命 / 渐隐曲线不变；仅航迹与船体泡沫在影内跟水体一起冷调压暗 |
| 实测帧耗时 | 整帧 **1.49~2.19 ms**；水面 Pass 0.37 ms（船上视角）/ 0.80~0.81 ms（俯视大面积水面）/ 0.41 ms（岸边视角） | 仍远低于 4 ms 预算 |
| 回归 | Release `/t:Rebuild`、`--flow-sim --island 1`、`--dump-world --island 1 --verify-route` | **0 warning / 0 error**；flow-sim PASS；dump-world PASS（地标 4 个）+ verify-route PASS |

**归档截图**（`docs/screenshots/`）：`V25_after_boat.png`（`--start=boat`，HUD 整帧 1.52 ms / 水面 0.37 ms）、`V25_after_shore.png`（岸边视角，整帧 2.08~2.19 ms）。

> 取舍：① 阴影覆盖范围由 CSM 级联决定（跟随 6 m / 航行 15 m 时只有相机附近十几~几十米），**远海与地形一样本来就不接影**；② 水面不投阴影（不写 CSM），浅滩不会被海床误遮，也就没有船体自身遮挡的水下暗部；③ 水面图案随时间动画，**本轮没有做逐像素 A/B diff**，影内水色与岸线投影的观感需用户实机确认；④ 参数只在 `Water.hlsl` 顶部两个 `#define`，着色器运行时编译、改完重启即生效。

## 三·二十、P3 V-27 阴影 bias/法线偏移调优 + O/B/N/T 全组合性能回归（2026-12-28 23:05）

**做了什么**：把接收端阴影偏移从「固定米数」改成**按级联纹素世界尺寸等比推导**——`ShadowPass::Update` 新增 `shadowParams2`（xyz = 各级一个纹素的世界尺寸），`SampleCascade` 用 `tanTheta = sqrt(1-N·L²)/max(N·L,0.05)` 推导法线偏移与深度 bias，4 个集中 `#define`（`SI_SHADOW_NORMAL_BASE/SLOPE`、`SI_SHADOW_BIAS_TEXELS/CONST`）就是全部旋钮；硬件光栅偏置保持 V-20~V-25 的 `1200 / 1.8`。同时补了 `--bench / --bench-sweep / --bench-view / --bench-frames / --bench-warmup / --bench-vsync` 离线回归工具（固定机位 + 每组合 240 帧中位数 + 墙钟帧间隔，结果写 `bench_report.txt`），并用它把 V-23 的疑点定案。

| 项 | 实现 | 验证 |
|---|---|---|
| 偏移公式 | `normalOffset = texelWorld×(0.75 + 0.85·tanθ)`；`bias = texelWorld·tanθ·1.6/depthRange + 0.0003`（`depthRange = 4·cascadeRadius + 200`） | 近级 2~3 mm 纹素 → 偏移 4~20 mm（旧值是 50~70 mm 的整体外推，是浮空主因）；远级按纹素等比放大 |
| 常量同步 | `PerFrameConstants` 624 → **640 B**（新增 `float4 shadowParams2`），`FrameConstants.h` / `SharedTypes.h` 双端 `static_assert` | 偏移 608 / 624、size 640 全部编译期校验 |
| 近景观感 | 鸟居柱脚、岩石根部、角色脚下沙地 | 投影**贴着根部起影**、无脱离；沙地 / 草地**无条纹 acne**；截图 `bin/cap_final_v0.png` |
| 远景观感 | 150 m 全景机位 | 坡面无条纹；树影偏淡属 2048²/3 级固有（同 V-21 结论），非本轮回归；截图 `bin/cap_final_v2.png` |
| 移动稳定性 | 偏移不含时间项 / 相机速度项；纹素对齐与 `SI_CASCADE_BLEND 0.12`、Poisson 每像素旋转（只用屏幕坐标）全部未动 | 代码性质上不会逐帧随机抖 / 爬行；航行换级联时偏移等比缩放 + 0.12 混合带，无跳变；**走动/转镜头/航行观感待用户实机确认** |
| 性能回归（vsync=0） | 16 组合，每格预热 90 + 采样 240 帧取中位数 | 整帧 **1.497（全关）~1.757 ms（全开）**，墙钟 2.88~3.33 ms；SHADOW **0.103**；开关边际 `O +0.129 / N +0.129 / B 0.000 / T 0.000`（`B`/`T` 只改强度与权重、Pass 永远执行，属既有设计） |
| 性能回归（vsync=1） | 同上 | 整帧 1.791~2.183 ms，墙钟 6.02~6.08 ms（165 Hz）；TAA 槽 0.351~0.476 ms **且与 `T` 无关** |
| V-23 定案 | 同内容、同组合下只切 vsync | 结论：那 0.43 ms 是**呈现节拍造成的时钟态/时间戳测量伪影**，不是色阶 ALU、也不是全屏读带宽（换「以天空为主」机位 TAA 槽仍 0.087） |
| 回归 | Release、`--flow-sim --island 1`、`--dump-world --island 1 --verify-route` | **0 warning / 0 error**；flow-sim PASS；dump-world PASS（地标 4 个）+ verify-route PASS |

**同轮修掉的启动事故**：为做逐像素对比临时加的 `--shot` 截帧（后台缓冲 `CopyTextureRegion` 到 UPLOAD 读回缓冲）会让 `CommandList::Close()` 返回 `E_INVALIDARG`，表现为启动几秒后弹「CommandList::Close 失败」。**该功能已整体移除**（含 `--shot` / `--bench-shot-frame` 解析与读回资源），正常启动路径恢复为一行未改；移除后单实例 60 s、镜像目录 40 s、双实例并发 30 s 均稳定。

> 取舍：① 远景树影仍淡（2048²/3 级 + Poisson 核的纹素密度上限，要更实需 4096²/4 级或 V-22 PCSS）；② `B`/`T` 仍是「零成本开关」（不省 Pass），要拿它们做「关掉省多少」的口径需让 `PostPass` 真正跳过 `RenderBloom`/`RenderTaa`；③ 本轮没做逐帧 A/B diff（水面/植被/云在动画），移动稳定性以「无时间项」的代码性质 + 固定机位截图作证；④ `GameContract.h` 零改动、改动留工作区未提交。


## 三·二十一、P1.5 主角换 KayKit Knight + 逐帧顶点动画（2026-12-29 02:30，H-01~H-09）

**做了什么**：把程序化 Q 版占位主角换成 **KayKit Adventurers「Knight」原版外观**（CC0，头盔 + 披风 + 右手剑 + 左手盾），做法是**离线逐帧烘焙顶点动画**而不是运行时骨骼蒙皮——工程保持零第三方依赖（不引 glTF 解析器 / 不存骨骼矩阵数组），运行时只多一次 `StructuredBuffer` 查表。

```
Knight.glb ──tools/bake_hero.py（纯 Python 标准库）──▶ assets/hero.sihero ──▶ 根 SRV t3 ──▶ VS 两次查表 + 一次插值
```

| 编号 | 内容 | 验证 |
|---|---|---|
| H-01 | `tools/hero_src/Knight.glb` 入库（412 KB，41 骨 / 6 蒙皮件 / 4 刚体挂件 / 7 段动画）；许可 → `assets/licenses/KayKit_Adventurers_LICENSE.txt`；`ASSETS.md` 新增「主角」整节 + 速览表口径修正 | 文件与许可就位；`bake_hero.py --list` 时代的源文件缺失提示已不再需要 |
| H-02 | `tools/bake_hero.py`：自写 GLB 解析 + 树形矩阵解算 + **41 骨 LBS 蒙皮** + `x=-x` 转左手系并翻绕序 + **调色板贴图最近邻取色写进顶点色** + 以 Idle 第 0 帧归一化到 **1.60 m**（脚底 y=0 / XZ 居中）+ 每帧一份**平滑法线**（重合顶点按 1 mm 量化求平均，供 inverted-hull 描边）+ 标准库 PNG 编解码 | 产出 `assets/hero.sihero` **15.97 MB**：5227 顶点 / 5432 三角 / 88 帧 / 6 段 @12 fps；文件长度与声明**逐字节相等**（脚本自检 + `--hero-check` 复算，含 64 B 头 + 44 B/段的段表） |
| H-03 | 离线拼图（正交投影 + 简单 Lambert，`docs/assets/preview_hero_bake.png`，8 姿态） | 与原版预览一致：**剑在右手、盾在左手**（镜像没造成左右互换，说明左手系转换正确）、面朝 +Z、灰甲 + 红宝石 + 红裙红披风 + 尖刺盾、脚底贴地、高 1.600 m |
| H-04 | 引擎加载与静态显示：`RootSignatureBuilder::AddRootSrv`；`Props::LoadHero`（magic/version/长度/顶点数/帧数全校验，失败保留程序化兜底并 WARN）；`PropMeshInfo::heroAnim` 标记；`Prop.hlsl` 新增 `HeroVSInput` + `VSMainHero` / `VSOutlineHero`；`PropPass` 新增 3 套 Hero PSO；**`PerFrameConstants` 640 → 672 B**（`heroAnim0/1`），双端 `static_assert` | `--hero-check` PASS（v=5227 f=88，6 段表与 `HeroAnim.h` 完全对齐）；实机跑通、`island.log` 无 ERROR；Release **0 warning / 0 error** |
| H-05 | 阴影同步：`ShadowDepth.hlsl` 新增 `VSMainHero`（b1 根常量 `heroAnim0/1` + 根 SRV t3），`PropPass::RenderShadow` 每级联喂同一份姿态 | 主通道 / 描边 / 阴影三 Pass **同一份 pose**，影子跟着动作走；阴影输入布局与植被共用一套，**VegetationPass 零改动** |
| H-06 | `gameplay/HeroAnim.h/.cpp` 状态机：Idle / Walk / Run 循环（按 `PlayerPose.speed` 选段，播放速率按速度 0.6~1.5 缩放）+ **0.12 s 交叉淡入** + 一次性动作 **0.08 s 混入 / 0.12 s 混出**，输出只有 `A0 A1 fracA B0 / B1 fracB mix` 8 个 float；`--anim-sim` 离线断言 | `--anim-sim` **全部断言通过**（静止 Idle 0..12 / 2 m/s Walk 13..25 / 7 m/s Run 26..35 / BREAK→Chop 53..66 自动混出 / LIGHT→Interact 36..52 / 通关 Cheer 67..87 且保持段权重=1 / 驾船隐藏并清权重 / 每帧帧号不越界） |
| H-07 | 一次性动作接线：交互成功 → `NotifyInteract(promptKey)`（`BREAK` → Chop，其余 → Interact）；`stageChanged → Cleared` → `NotifyCleared()`（Cheer 停在末帧 3.2 s，覆盖 3.6 s 结算环绕运镜）；驾船/上下船 → 隐藏并复位待机 | 逻辑经 `--anim-sim` 覆盖；**用户实机复测通过（2026-12-29）**：待机 / 走 / 跑 / 点灯 / 击碎 / 推块 / 登顶欢呼均正常 |
| H-08 | 视觉收尾：描边用烘焙平滑法线（inverted-hull 不裂）；缩放 1.2 → **1.0**（新模型已按 1.60 m 实高烘焙）；F1 面板新增「角色 : 动画 …」读数（`UiText::HudHero`） | 实机截图（`--bench --bench-view=0` 固定机位）确认：骑士完整可见、盔甲/红宝石/剑盾/描边/接触阴影正常、站在坡面上不浮空；HUD 读数 `Idle f4.4 0.0 m/s` 正常刷新 |
| H-09 | 文档收口 | `ASSETS.md`（主角整节 + 授权 + 复现）、`STATUS.md`（本节 + 三·/四/五）、`PLAN_HERO.md`（标记完成）、`README.md` §1、`WORKLOG.md` |

**首轮实机反馈修掉的两个问题（2026-12-29 02:35，用户复测发现）**：
1. **寻址布局不匹配（严重）**：`hero.sihero` 的动画表是「**块主序**」（整块位置 → 整块着色法线 → 整块平滑法线），而 `HeroAnim.hlsl` 首版按「按帧交错」写成 `(f*3+k)*N+v`。后果：位置实际读到 `f*3` 帧 → **播放速度 3 倍**（站着不动也像在跑），且 `f ≥ 30` 越出位置段读到法线段 → **奔跑段（26~35）整只模型炸开**。改为 `k*(F*N) + f*N + v`（新增 `SI_HERO_FRAME_COUNT 88`），`HeroAnim.h` 加 `static_assert` 固定帧数与 HLSL 宏同步。
2. **加载期布局自检**：`Props::LoadHero` 现在会核对——法线块抽样必须是单位向量、逐帧最低点 `y` 不得低于 −0.35 m（读到法线段会塌到 −1 附近）。实机输出「块主序 3×88×5227，逐帧最低点 **−0.032 ~ 0.069 m**」，即 88 帧全部读在位置段、脚底贴地。这类「数据布局 / 着色器寻址」错位以后会**在 `--hero-check` 阶段直接报警**，而不是等实机看到模型炸开。

**同轮踩到并修掉的坑（重要，写进 `COLLABORATION.md` §「共享着色器入口」）**：一开始把动画标记做成 `PropInstance.pad0 → anim` 并在 `Prop.hlsl` 的共享 `VSInput` 里加 `INSTANIM`，结果 **`CollectiblePass` 复用同一个 `VSMain` 却只有旧输入布局**，启动时 `CreateGraphicsPipelineState(Collectible)` 直接 `E_INVALIDARG` 致命退出。改成「**共享入口一行不动，主角单独一套 `Hero*` 入口 + 单独 PSO**」，输入布局与根签名对其它 Pass 完全不变，收集物恢复正常。教训：`Prop.hlsl` 的 `VSMain` / `VSOutline` 被 `CollectiblePass` 共用，**改共享顶点签名等于改别人的 PSO**。

**性能**：主角多 5432 三角 + 1 个实例 + 一次 `StructuredBuffer` 查表（5227×3 个 float3 读两次），阴影/描边/主通道各一份。`--bench --bench-view=0` 固定机位整帧仍在既有区间内（本机 RTX 3060 Laptop，HUD 分项「道具」0.16 ms），显存 **+15.79 MB**（动画缓冲）。

> 取舍：① 只烘了 6 段（Idle / Walk / Run / Interact / Chop / Cheer），缺 Jump / 受击 / 死亡——没有对应玩法需求，加段落要改 `HeroAnim.h` 的段表 + 重烘；② 步频按速度线性缩放，**脚底是否打滑只能靠真机看**，`kWalkRef/kRunRef` 是可调常量；③ 未做 LOD / 远处降帧；④ 角色是「原版外观」，换装（休闲版去头盔披风武器）只支持 `--variant casual` 重烘；⑤ 改动留工作区未提交。



## 三·二十二、P4 氛围 V-28 石灯克制点光 + V-29 太阳时段随流程推进（2026-12-29 14:10）

**做了什么**：按 `ROADMAP_V2.md` P4 的两条规格，把「点亮石灯有光照反馈」与「越接近登顶、越接近黄金时刻」两件事补上。核心约束是文章第 3 个坑「**多光源打架会切碎硬边色阶**」，所以点光**不做真点光**，只做**一盏加性环境染色**。

| 编号 | 内容 | 验证 |
|---|---|---|
| V-28 | `PerFrameConstants` **672 → 704 B**：新增 `pointLightPosRadius`（xyz = 灯室中心世界坐标, w = 影响半径 6 m）与 `pointLightColorIntensity`（rgb = `(1.0,0.66,0.32)` 暖橙, a = 强度 1.0，**0 = 关闭**），双端字段 + `offsetof/sizeof` 断言同步。`StylizedLighting.hlsl` 新增 `LanternFill(albedo, worldPos, N, scale)`：衰减 `(1−d/r)²` 在半径处连续到 0（无硬圈）、朝向用 **wrap 半兰伯特**（背光面也有一点暖，不会多出第二条明暗交界）、**完全不查 Ramp 色阶、不另算阴影**。`StylizedShade` 增加 `worldPos` 参数并把它加进返回值；Terrain / Prop / Vegetation / Debris 四个调用点同步；`Prop.hlsl` 里自发光网格（灯罩纸窗）传 `pointFill = 0` 退出补光，避免灯罩叠暖过曝 | 实机走到 `1_lantern_01` 按 `E`：纸窗暖橙发光（既有 `lantern_glow`）+ 灯脚一圈暖色光池；截图放大 2× 确认衰减平滑、**无硬边圆环**、灯罩没有过曝、远处无溢出。未点亮时强度 0，`LanternFill` 在首个分支就返回 → 全岛画面与改动前逐像素一致 |
| V-29 | `Renderer` 新增 `SunTimeForStage(FlowStage)` 表 + `UpdateSunStage(dt)`（指数缓动 `kSunStageTau = 1.15 s`，≈3 s 收敛 95%）：Intro/ToLantern `elev 0.74 / azim 0.72`（原值）→ ToRock `0.66/0.80` → ToBlock `0.58/0.88` → ToSummit `0.50/0.96` → **Cleared/Epilogue `0.40/1.06`（黄金时刻）**；只改这两个角，`RecomputeSun` 里的色温 / 天空上色 / 地平线雾色 / 环境光抬升全部自动跟随，`ShadowPass` 每帧读 `m_sunDir` → 影子跟着变长。到位后不再重算（省一次色板推导）；**V-19 重开**阶段回 `Intro` → 太阳随开场缓回清晨 | 黄金时刻 A/B（同取景、把阶段钳到 `Cleared` 的临时探针）：全画面均值 **R 123→117 / G 142→120 / B 94→60**（明显转暖、整体略压暗），阴影方向同步偏西；探针已还原，未留临时改动 |

**性能 / 回归**：`LanternFill` 在强度 0 时一条分支返回，点灯后也只是每像素几次乘加 → 实测整帧 **2.05~2.13 ms**（改动前同机位 2.07~2.34 ms，噪声内）。Release 全量重建 **0 warning / 0 error**；`--flow-sim --island 1/2`、`--dump-world --island 1/2 --verify-route`、`--hero-check`、`--anim-sim` 全部 PASS；`island.log` 无 ERROR/WARN。`GameContract.h` 零改动，`WaterPass` 根签名与水面光照未动（石灯在海岛上，水面不在影响半径内）。

> 取舍：① 只支持 **1 盏**点光（数据里也确实只有一座石灯）；要加第二盏得把字段扩成数组或另起 CBV，按「克制」原则暂不做；② 点光**不投影**（没有第二套 shadow map），所以它不会在石块/角色背后留下第二道影子——这正是避免切碎色阶的代价，如果以后要「灯笼照亮墙角」那种效果得走 V-31 的接触阴影补强；③ 太阳时段按**阶段**离散推进而不是连续时间轴，所以同一阶段内阳光是稳定的（不会因玩家磨蹭而变天）；④ 黄金时刻的实际观感（是否够暖、阴影是否够长）留用户实机判定，参数都在 `SunTimeForStage` 一张表里；⑤ 改动留工作区未提交。



## 三·二十三、P4 V-31 接触阴影补强（2026-12-29 14:25）

**做了什么**：文章里「阴影要**无处不在**」的最后一块——贴在物体脚下的软暗斑。原先只有道具在摆放阶段烘一批静态贴地暗斑（`Props::BuildContactMesh` 的 3×3 网格），**主角脚下完全没有**，且岩石/石块这两件程序化交互物也没烘。

| 内容 | 做法 | 验证 |
|---|---|---|
| 主角脚下跟随暗斑 | `Props` 新增独立缓冲 `m_heroContactVb/Ib`（9 顶点 + 24 固定索引，与静态暗斑共用 `VSContact/PSContact` 与 `m_contactPso`）；`UpdateHeroContact(terrain, x, z, radius, strength, uploader)` 每帧按 `PlayerPose` 重写 3×3 顶点（贴合地形高度 +0.07 m）并上传；`PropPass::Render` 在静态暗斑之后、主角网格之前画一次。`Renderer` 每帧调用，半径 0.58 m、强度 0.55；**隐藏（驾船/上船过渡）或 `RespawnSink() > 0`（落水下沉）时强度归零**，不在地上留一块浮空黑影 | `--bench-view=0`（俯视脚底）实机截图：脚下一圈柔边暗斑，无硬边黑圈、无浮空；强度 0.42 时几乎看不出、1.0 时偏重，最终取 0.55 |
| 岩石 / 石块接触暗边 | `InteractBinding` 记录 `contactBaseVertex / contactRadius / contactStrength`；`SetupInteractables` 为 `rock_block`（半径 1.85 / 强度 0.50，岩体半宽 ≈0.99、对角 ≈1.26 m，**半径必须伸到轮廓外**否则暗斑整块压在岩体下面看不见）与 `stone_block`（1.35 / 0.46）各烘一块；`SyncInteractables` 里 **岩石击碎后把该块强度重写成 0 并上传（不留原地黑影）**、**石块每推进一档把暗斑搬到新落点**（否则石头走了、黑影留在原地） | 临时把岩石挪到鸟居前（`bench-view=1`）截图 + 像素采样：暗斑落在岩体轮廓外，边缘柔和；挪岩石/熄灭逻辑走的是与石块相同的部分上传路径（`UploadContacts`） |
| SSAO 半径 / 强度微调 | `Post.hlsl` 半径曲线 `clamp(distCam*0.006, 1.0, 4.0)` → `clamp(distCam*0.0055, 0.85, 3.4)`（近处更贴脚、远山少糊）；`Renderer` 的 `postParams.z` 强度 `0.80 → 0.86` | 实机看草坡/沙滩/岩石近景：接触缝略压深，无大范围脏灰、无噪点环 |

**性能 / 回归**：新增每帧一次 252 B 顶点上传（与既有 hero/boat 实例上传同路径）+ 一次 24 索引 Draw → `--bench --bench-view=0` 整帧 GPU **1.94 ms**（改动前同机位 2.05~2.13 ms，噪声内；PROP Pass 0.045 ms）。Release 全量重建 **0 warning / 0 error**；`--hero-check`（v=5227 f=88 OK）、`--anim-sim`（全部断言通过）、`--flow-sim --island 1`、`--dump-world --island 1 --verify-route` 全 PASS；`island.log` 无 ERROR/WARN。`PerFrameConstants` 仍 704 B（本轮不加字段），`GameContract.h` 零改动。

> 取舍与排查记录：① 静态暗斑的 `PSContact` 用径向 `smoothstep × strength` 的 alpha，**在过曝的亮沙滩/山顶浅色地面上观感很弱**（越亮的地面越看不出），本轮把岩石/石块强度从 0.26 级提到 0.46~0.50 才读得出来；② 排查过程中一度怀疑「接触暗斑没被绘制」，用**纯红 PS + 属性诊断 PS（R=strength、G=径向距离）+ 像素采样**确认几何与三个顶点属性都正常（诊断盘 R≈76 ≈ strength 0.32），问题只是**对比太弱**，诊断改动已全部还原（`git diff` 里 `Prop.hlsl` 只剩 V-31 之外零改动）；③ 暗斑仍是**平面贴地暗斑**，不做按光源方向的拉伸（那属于真接触阴影/PCSS，V-22 范围）；④ 主角暗斑按地形高度取点，站在船甲板/石块顶上时不会跟随（此时 `heroVisible` 或地形取点不适用，属已知局限）；⑤ 改动留工作区未提交。


## 三·二十四、P4 V-32 描边距离衰减 + 透明穿帮目检（2026-12-29 14:30）

**做了什么**：文章第 4 个坑「**远处描边糊成一片**」——后处理 OUTLINE 是 1 px 的 Roberts Cross，**与距离无关**，远山上每棵树/每块碎石的剪影各画一根，密度一高就成黑网。

| 内容 | 做法 | 验证 |
|---|---|---|
| 后处理描边按距离淡出 | `Post.hlsl` 的 `PSOutline` 在最终 alpha 上乘 `farFade = lerp(1.0, 0.45, smoothstep(40, 320, wC))`：40 m 内全强度不变、320 m 外降到 45%，**岛体/海岸剪影仍可读、远处的细碎剪影不再抢眼**（法线边原有 80~240 m 的 `nearFade` 保留，两层叠加只会更干净） | `--bench-view=2` 整岛远景：树冠/岩石剪影清晰但不成黑网；`--bench-view=1`（鸟居近景）柱脚与地面描边仍是全强度、地面无多余墨线 |
| 道具背面描边（不改） | 结论：**不需要加距离衰减**。`VSOutline/VSOutlineHero` 的壳宽是**世界单位** `0.022 m × instOutline`，投到屏幕上随距离自然变细（100 m 处 ≈0.2 px），天然不会「越远越粗糊成一片」；远端靠 TAA 收掉亚像素闪烁 | 远景全景里船/石灯/鸟居的墨线随距离变细，无变粗/发黑 |
| 透明穿帮目检 | 描边 Pass 在**植被/水面/云团之前**执行，后绘制的半透明物体自然覆盖落在它们背后的墨线 | `--bench-view=3`（码头近海）放大 2×：船体水线下**没有墨线从水面透出来**、船尾泡沫环干净；`--bench-view=0/1` 草叶没有被整株描成黑边；远景天空的云团无描边 |

**性能 / 回归**：`PSOutline` 只多一次 `smoothstep` + 一次 `lerp` → `--bench --bench-view=0 --bench-frames=240` 整帧 **1.948 ms**（OUTLINE 0.246 ms，改前 0.243 ms，噪声内）。Release **0 warning / 0 error**；`--hero-check`、`--anim-sim`、`--flow-sim --island 1`、`--dump-world --island 1 --verify-route` 全 PASS；`island.log` 无 ERROR/WARN；`PerFrameConstants` 与 `GameContract.h` 均零改动。

> 取舍：① 衰减是**距离**驱动而不是「屏幕密度」驱动，所以近距离的密集细节（成片灌木）仍会各画一根墨线——这正是赛璐璐想要的「线稿感」，没有再按密度抑制；② 远端淡到 45% 而不是 0，是为了保住海岸线与山脊的可读性，如果实机觉得远山仍重，把 `farFade` 的下界从 0.45 调到 0.3 即可（单点常量）；③ 道具描边不引入 alpha 混合（描边 PSO 是不透明 + `CULL_FRONT`），避免同一壳叠加两次导致墨色变深；④ 改动留工作区未提交。


## 三·二十五、P2 V-18 关卡数据收口 + 推块跟随 + 上船点校验（2026-12-29 17:15）

**做了什么**：P2 最后一项 **V-18**（按实际地形确认岩石「堵路」、石块槽位、8 个收集点都在可走区域；`--verify-route` 扩展校验），顺带清掉两条遗留体验债（推块时玩家不跟随、出生点后撤后不在上船半径内）。

| 内容 | 做法 | 验证 |
|---|---|---|
| 走路可达性校验（新） | `WorldRuntime::VerifyRouteWalkability`：地形按 `QuerySurface` 口径栅格化成 2 m 网格（192×192），8 邻接 BFS 求 spawn 可达域；硬校验 **山顶 / 3 交互物 / 8 收集点 / 推块槽位 / 上船点** 全部走得到（旧校验只是「直线每 10 m 抽样陆地覆盖 ≥ 50%」，绕不开悬崖与深水） | 岛 1 `可走格 13109 / 可达 13097`、五项全 OK；岛 2 同（16615 / 16599） |
| 岩石堵路校验（新） | 要求岩石落在 **spawn→山顶 BFS 最短路 3 m 内**（否则玩家不碰它就能上山 → FAIL），再量岩石处**可走走廊宽度**（≤ 岩石+玩家直径 2.6 m = 堵死隘口；更宽 = WARN「可绕过」）；并打印主路径最窄三处走廊候选，供改数据时选点 | 岛 1 岩石距主路径 **0.0 m**、走廊 **1.0 m** → 「堵死隘口，必须击碎才能上山」；候选 `(-27,105) 1.0 / (-27,45) 4.0 / (-25,117) 14.0 m` |
| 关卡数据修正 | 岛 1 岩石 `(30,60)` → **`(-27,105)`**（原位置距主路径 **57 m**，等于没挡路）；岛 2 岩石 `(-60,40)` → `(-65,53)`（原 5.7 m；该岛主路径最窄 14 m 无隘口，实物上只能「在路上」，WARN 如实记录） | `--dump-world --island 1/2 --verify-route` **双 PASS** |
| 碰撞半径去硬编码 | `CollidesInteractable` 的 `0.55 / 0.95 / 0.70` 提为 `kLanternBlockRadius / kRockBlockRadius / kBlockBlockRadius`，玩家碰撞与离线校验共用（ini 的 `radius` 是可交互半径，与物理阻挡分开） | 无行为变化（同一数值） |
| 推块时玩家跟随（体验债①） | 新增 `PlayerController::Nudge`（复用「可站 + 台阶 ≤ `kStepHeight` + 不撞交互物」行走规则）；`GameSession::Update` 在推块缓动前后各取一次石块世界位置，把**同帧位移补给玩家**；仅当玩家距石块 ≤ `kInteractRadius + 0.5 = 3.0 m` 且在推动轴后方（`cos ≥ 0.5`）才跟 | 临时数据（spawn 挪到石块旁 2.5 m、去掉 `requires`）+ 注入 `E`×4：4 档全触发、石块 `0→1.6→3.2→4.8→5.97` 进槽，玩家 `(21.5,-52.0)→(18.4,-46.9)`，终态距石块 2.5 m（改前只第一档触发、随后距离涨到 4.09 m 就交互不到）；临时改动/日志/截图已还原删除 |
| 上船点校验（体验债②） | 不挪出生点（V-19 刚为取景后撤到 `(-22,143)`），改为断言「码头 `kBoardRadius = 2.6 m` 内存在**走得到且水深 ≤ `kFallDepthIn = 0.65 m`** 的格子」 | 上船点 `(-23,149)`：距船 **2.51 m**、水深 **-0.61 m**（干脚），从出生点走 8.3 m 浅滩即到，途中不会触发落水判定 → 体验债变成「多走几步」，并有离线断言兜底 |

**性能 / 回归**：`--bench --bench-view=0 --bench-frames=240` 整帧 **1.951 ms**（改前 1.948 ms，噪声内；本轮只动 CPU 侧逻辑与离线校验，`PerFrameConstants` / `GameContract.h` 零改动）。Release **0 warning / 0 error**；`--verify-route`（岛 1/2）、`--flow-sim --island 1`、`--hero-check`（v=5227 f=88）、`--anim-sim` 全 PASS，`island.log` 无 ERROR。

> 取舍：① 可达性网格只在离线自检里用（2 m 格、8 邻接），运行时行走仍是逐帧 `QuerySurface`，不改任何玩法数值；网格会低估 1 m 级窄口（所以走廊宽度单独用 0.5 m 精度量）；② 岩石「必须在主路径 3 m 内」是硬 FAIL（目标链要求它挡路），「走廊够不够窄」只 WARN（岛 02 这种宽滩原型确实没有隘口）；③ 推块跟随只在「贴石块 + 在后方」时补位移，且同样走可站/台阶/碰撞校验，宁可石块自己滑走也不把玩家推进水里/坡里；④ 出生点保持 `(-22,143)`（取景优先），上船那段浅滩用断言兜底；⑤ 改动留工作区未提交。




## 三·二十六、P5 收口 V-33 音效可听辨 + V-34 HUD 键位文案（2026-12-29 17:20）

**做了什么**：P5 收口前两项——把「代码合成的单调提示音」换成按事件区分、可听辨且不爆音的音效；把 HUD 按键行/标题/窗口标题与真实键位对齐。

| 内容 | 做法 | 验证 |
|---|---|---|
| 音色重做（V-33） | `src/audio/Audio.cpp` 合成器重写：采样率 22.05 kHz → **44.1 kHz**，浮点混音后统一归一化。四类生成器：`AddTone`（带鞘式平滑起音的扫频单音 + 二/三次谐波）、`AddBell`（1 / 2 / 2.76 / 4.07 非谐分音钟声，高次分音衰减更快）、`AddNoise`（截止频率指数扫动的一阶低通噪声，按稳态增益补偿响度）、`Finalize`（峰值归一化 + 首尾 2/6 ms smoothstep 淡入淡出） | `--audio-check` **13/13 OK**：峰值全部 0.72（−2.8 dBFS）、首尾样本恒为 0、无满幅样本、最大相邻跳变 ≤ 0.56、直流 ≤ 0.002 |
| 事件音色区分 | 点灯 = 火苗起势噪声 + C5/G5/C6 暖钟；击碎 = 低频闷响 + 宽带碎裂 + 三次碎屑迸溅；推石块 = 窄带石面摩擦 + 低频滚动；收集 = A6 金属小叮；登顶 = 五音上行 + 大三和弦长尾；UI 开/合 = 布面轻弹 + 上下行二音；上船 = 水花 + 船板轻响、下船 = 反向；发现新岛 = 四音上行钟声；存档/目标 = 柔和两音 | 每个事件配方、时长（75 ms~1.70 s）、音高走向都不同；听感区分度依赖配方差异而非音量 |
| 防爆音（V-33） | ① 端点：`Finalize` 强制首尾淡入淡出，任何配方都不可能留下非零端点；② 峰值：全部归一化到 0.72，多条音同时播叠加也不削波；③ 重触发：XAudio2 由「每种 1 条声部 + Stop/Flush」改为**每种 2 条声部轮转**（旧波形自然收尾到 0，不在半途被切断）；④ 方波换成三角/正弦，去掉了原 `kWaveSquare` 的硬边谐波 | 自检指标 + 日志确认「13 个音色 × 2 声部轮转」；`Init` 仍保留 XAudio2 → winmm → 静默三级降级 |
| HUD 文案（V-34） | `UiText.h`：`HudTitle` 改为「赛璐璐海岛 · 卡通阴影 + TAA + 描边 + SSAO + 泛光 + ACES」；`HudKeyCam` 补「E 交互（含上船·下船）」并修正 `R` 的误导性括注；`HudKeyMisc` 补 `F9 重建设备`；新增 `HudAudio`「音效 : %s（13 种事件音 · 主音量 45%%）」；`Renderer` 面板加音频后端读数行；窗口标题 `StylizedIsland - 风之屿 · 神社之岛（第一关）`（去掉过期的 M5） | 实机 1080p 截图逐行核对：F1 面板 22 行全部在框内、长按键行未溢出/未被裁切、新增汉字正常出字形、`音效 : xaudio2` 与实际后端一致 |
| 键位一致性审计 | 逐条比对 `GameInput::Poll` / `Camera::UpdateOrbit` / `main.cpp` 与 HUD 文案：`WASD`、`Shift`、鼠标视角、滚轮、`E`、`R`、`TAB`、`M`、`F1`、`V`、`O`、`B`、`N`、`T`、`F9`、`ESC`、漫游 `Q/E` 全部一致；`C`（旧切相机）、`F`（旧交互）在 `src/` 内已无残留 | 无「HUD 提示了但按键没用」或「按键有用但 HUD 没写」的项 |

**性能 / 回归**：`--bench --bench-view=0 --bench-frames=240` 整帧 **1.938 ms**（改前 1.951 ms，噪声内；音频只在事件时提交缓冲，GPU 侧零改动）。Release **0 warning / 0 error**；`--audio-check`、`--hero-check`、`--anim-sim`、`--flow-sim --island 1/2`、`--dump-world --island 1/2 --verify-route` 全 PASS。日志确认 `音频占位：XAudio2 就绪（13 个音色 × 2 声部轮转，44.1 kHz 单声道；主音量 0.45）`。

> 取舍：① 仍是代码合成（不引入外部音频资源文件，保持「零第三方资源 + 单 exe 可跑」），换正式素材时只需改 `BuildClipPcm` 的配方；② winmm 回退后端同时只能播一条 `PlaySound`，叠音会互相顶掉——但它是无声卡/老系统兜底路径，正常环境走 XAudio2；③ 音色不做空间化（无 3D 衰减/方位），事件音属于 UI 级反馈。

### V-36 演示材料 / V-37 质量门（同日 17:45~17:50）

- **V-36**：`docs/screenshots/` 归档 8 张 1080p 级实机图（开场落位 / 石灯点亮 / 隘口岩石 / 击碎碎石 / 海图 / 整岛远景 / 码头海面 / 720p 缩放），`DEMO_SCRIPT.md` §3 给出 3 分钟分镜 S1~S9。**推石块特写与登顶结算 2 张待真人补拍**（键位注入只能可靠触发 `E`/`F1`/`M`/`V`，按住 `W` 走路在实机不生效，没有伪造画面），命名与做法已写进 `DEMO_SCRIPT.md` §3 注。
- **V-37 质量门（全部通过，提交待确认）**：Release **0 warning / 0 error**；`--bench` 默认机位 **1.943 ms**、整岛远景 **2.190 ms**；`--bench-sweep` O/B/N/T **16 组 1.680~1.959 ms**；`--test-device-lost` 重建 3 次无 ERROR/WARN；`--audio-check` / `--hero-check` / `--anim-sim` / `--flow-sim`（岛 1·2，含重开用例）/ `--verify-route`（岛 1·2）共 7 项 exit 0。数据见 `PERFORMANCE.md` §13。
- **待办（需负责人确认）**：把工作区改动提交并合并到 `main`（按项目约定，提交/合并必须先征得同意）。

## 三·二十七、P5+ V-43 山顶鸟居正午过曝修复（2026-12-29 20:55）

**症状**：`--bench --bench-view=1`（山顶鸟居俯视）裸岩地面接近纯白、细节全丢；区域亮度统计 **≥240 的像素占 80.2%，最大 255**。

**根因**（逐分量读数定位，不靠肉眼）：地形的 `roughness≈0.55` 让「风格化高光块」在地面上成立了 —— 正午俯视机位下，平地法线与「太阳→视线」几乎构成镜面反射几何，`N·H≈1` 在整片平地上都成立，`smoothstep` 高光于是铺满全屏。实测分量：`albedo 0.49 / lit 0.45 / ambient 0.20 / specular 0.30 / rim 0.004` —— **高光项与直射项同量级**才是白掉的主因（曾被怀疑的 Rim 实测几乎为 0）。

| 改动 | 内容 |
|---|---|
| `shaders/Terrain.hlsl` | 地形 `roughness` 兜底抬到 **0.95**（高光幅度 (1−r²) 0.70→0.10，只剩 ~4% 干岩反光）；裸岩顶面 albedo **0.76→0.46**（底 0.52→0.34）、沙 **0.99/0.87/0.62→0.86/0.76/0.55**、高海拔草 **0.68/0.86/0.28→0.46/0.60/0.21**（保留「越高越黄绿」） |
| `shaders/common/StylizedLighting.hlsl` | 新增 `HighlightShoulder()`（`SI_HIGHLIGHT_KNEE 0.62`）：对 `lit+ambient+specular+rim` 合光结果做 C1 连续指数软膝，knee 以下逐字不变、以上渐近 1.0；色阶是分档常量 → 同档同比例压缩，**档间仍是硬边**（不破坏赛璐璐色阶） |

**验证**：同机位 **≥240 像素 80.2%→0%**、最大 255→**214**、均值 216→162（直方图由「240–255 占 80%」变「176–207 占 82%」）；`--bench-view=0/2/3` 无回归（整岛草仍鲜绿、码头沙滩暖米白、水面/船体正常）。Release **0 warning / 0 error**，整帧 **1.963 ms**（改前 1.943，噪声内），7 项离线自检全部 exit 0。

> 取舍：① 不做自动曝光/曝光补偿（全局压暗会连累已验收的远景与码头机位），只在材质与合光两头收口；② 地形高光没有完全置零，留 4% 让干岩/沙面仍有极轻的反光感；③ 软膝只压「合光后」的峰值，不改任何色阶阈值、不改光照模型本身。
>
> **同轮试做 V-26 云影 → 回退**：按 ROADMAP 配方试了两版噪声（`Fbm2` / 自写 sin 哈希值噪声）、强度 0.18~0.55、尺度 330/180/70 m，实机都看不到云团（整岛机位岛面平均亮度 57.00→56.88）；把系数临时钉成常数立刻变暗（→50.12），证明接线正常、是噪声场在该坐标下退化。要做云影需先替换 `Noise.hlsl` 的基础噪声（影响地表斑点/水面泡沫/风场，须单独 A/B），故本轮回退，`StylizedLighting.hlsl` 只留结论注释。

## 三·二十八、P2 V-17 可选：`save.ini` 落盘存档（2026-12-29 15:56）

**做了什么**：把「可推导的进度状态」写盘，进程重启后能从石灯继续（此前只存在内存，关掉即丢）。

| 项 | 内容 |
|---|---|
| 文件位置 | **工作目录 `save.ini`**（与 `island.log` 同层）。不放 `%LOCALAPPDATA%`：实测该环境进程写那里报 **errno 13 EACCES**；启动器已同步改为把 `save.ini` 与 `island.log` 一起拷回 `bin\`，下次启动镜像回运行目录即生效 |
| 写什么 | `version / island / stage / elapsed / save.has·x·z / interact.N.state·push / collect.N` —— 只写可推导状态，不写相机与画面 |
| 写入时机 | 交互（点灯/击碎/推块）或收集变化 → 置脏 → **节流 0.8 s** 落盘（连按 E 推块不会每帧写文件）；先写 `.tmp` 再改名，进程被杀不会留半个存档 |
| 读取时机 | `GameSession::Update` 的**第一帧**（世界/交互物/存档点就绪后，只读一次）；坏档、版本不符、岛号不匹配都只打一条日志并从头开始 |
| 读档后状态 | 交互物状态与推块行程直落（不发事件、不重走前置链）→ 收集掩码恢复并重算计数 → 存档点恢复 → `GameFlow::RestoreSnapshot` 恢复阶段与用时（**不刷「目标已更新」横幅**）→ `ResetToSavePoint("读取存档")` 把角色放回石灯旁并归位船/模式 |
| 与重开的关系 | 结算后按 `R` 整关重开会**删除** `save.ini`（否则下次启动又把旧进度读回来） |
| 已通关的存档 | 阶段 ≥ `Cleared` 时置 `m_resultEntered`，读档不重放登顶环绕/结算面板 |

**涉及代码**：`gameplay/GameSession.{h,cpp}`（`WriteSave` / `TryLoadSave` / 脏标记与节流 / 重开清档）、`world/Interactable.{h,cpp}`（`RestoreState`）、`world/WorldRuntime.{h,cpp}`（`CollectedMask` / `RestoreCollectedMask`）、`gameplay/GameFlow.{h,cpp}`（`RestoreSnapshot`）、根目录 `一键启动StylizedIsland.bat`（把 `save.ini` 拷回 `bin\`）。`GameContract.h` **零改动**。

**验证**（本机实跑）
- 手写一份存档（岛 1 / `stage=1` / 存档点 `(-20,134)` / 收集 1·8 中的第 2 个）→ 启动日志：`读档恢复收集物：1 / 8` → `读档恢复流程：阶段 TO_LANTERN，用时 8.00 s` → `存档点复位（读取存档 / 石灯存档点）：角色 (-19.8, 132.6)` → `读档完成`；截图确认角色站在石灯旁、`[E] 点灯` 提示与「当前目标：点亮石灯」都对。
- 落盘路径：置脏后 0.8 s 日志出现 `已落盘存档：save.ini（阶段 TO_LANTERN，交互物 3，收集 1 / 8）`，文件内 `elapsed` 从 8.00 变为 8.80 —— 确认是程序重写而不是原文件。
- 删掉存档再启动：`无存档（save.ini）：从头开始`，正常出生，且不会凭空生成存档文件。
- 回归：Release **0 warning / 0 error**；`--flow-sim --island 1/2`、`--dump-world --island 1/2 --verify-route` 全 PASS，`island.log` 无 ERROR。

> 已知边界：① 读档会走一次 `ResetToSavePoint`（相机随之归位、TAA 作废），与按 `R` 的表现一致；② 不保存海图迷雾进度与镜头朝向；③ 交互/收集是**变化即脏 + 0.8 s 节流**，不是每帧落盘，进程被强杀可能丢最后不到 1 s 的进度；④ 存档点之外的位置不保存（读档回到石灯或出生点）；⑤ 尚未做「多存档槽/删除存档」的界面。

## 三·二十九、分辨率适配复测：720p / 4:3（2026-12-29 17:08）

**背景**：此前只有 1080p 实机图，720p~1440p 只按等比公式核对过；且窗口尺寸被系统钳制到工作区高度，没法用拖窗口的方式验。

| 项 | 内容 |
|---|---|
| 新增开关 | `--resize=WxH`（覆盖初始客户区，默认 1920×1080）、`--no-hud`（启动即收起左上角调试面板，录演示/截图用；F1 仍可展开）。实现只在 `main.cpp` + `Renderer.h` 的 `GameLaunchConfig`，渲染逻辑零改动 |
| 720p（`--resize=1280x720`） | ✅ 通过：交换链按 1280×720 创建，**画面无拉伸**，罗盘/目标行/`[E]` 提示位置正常可读，帧时间 1.37 ms。截图 `docs/screenshots/RES_720p_player.png` |
| 4:3（`--resize=1024x768`） | ✅ 可用但**非目标比例**：竖向 FOV 一致、横向视野变窄（正确行为），HUD 居中不出界；目标行与罗盘在 4:3 下略挤（上下间距按 `h/1080` 缩放，比例越窄越贴），16:9 无此问题。截图 `docs/screenshots/RES_1024x768_player.png` |
| 1440p | ⚠️ **本机无法验证**：显示器只有 1920×1080，2560×1440 窗口会被工作区钳制。只能按等比公式与 720p/4:3 的表现推断（同一套 `s = h/1080` 缩放 + 交换链重建路径） |
| 缩放口径 | HUD 与后处理都按 `s = min(w,h)/1080` 缩放，交换链随 `WM_SIZE` 重建；本次两档实测与 1080p 表现一致，无糊、无错位 |

> 备注：`--no-hud` 只收起调试面板，不影响罗盘与目标行；本机用 `keybd_event` / `PostMessage` 都注入不进游戏窗口（原因未查，疑似进程权限），所以改用启动开关而不是按 F1。

## 三·三十、P3 V-22 PCSS 真半影（2026-12-29 17:4x）

**问题**：V-20 是「固定核半径 Poisson」——树冠、鸟居横梁、岩石根部投下的影子宽度一样，全是同一档软边，
所以近处贴地的接触影也发虚、远处悬空的影子又不够虚。

**做法**（`common/StylizedLighting.hlsl` 的 `SampleCascade` 第 3 段，采样点数不变，只多 8 次 `Load`）

| 步骤 | 内容 |
|---|---|
| ① blocker search | 在「请求核 × `SI_PCSS_SEARCH_SCALE(3.0)`」的范围内用 8 个方向探针找遮挡体，累计其投影深度（用 `Load` 按纹素直读：比较采样器给不出深度，也避免新增采样器） |
| ② 半影宽度 | `gap(米) = (接收面深度 − 遮挡体平均深度) × 本级深度范围`；`半影(米) = gap × SI_PCSS_LIGHT_SIZE(0.16)` |
| ③ 换成 uv 半径 | `uv/m = 1/(2×级联半径)`，clamp 到 `[0.75 纹素, SI_PCSS_MAX_TEXELS(4)]`，再喂给原来的 16 点 Poisson |
| 参数口径 | 太阳真实角尺寸只有 0.0047（0.26°），直接用几乎全硬；取 0.16（≈9°）作为**风格化柔和度**。上限 4 纹素（0 级约 0.12 m）是「克制」的关键：先试 10 纹素，边缘出现 30 px 长的大斜坡 + 明显颗粒抖动，收到 4 纹素后才既软又不糊 |

**A/B 证据**：`docs/screenshots/V22_pcss_before_after.png`（左 = `SI_PCSS_SEARCH_SCALE 0` 即退回 V-20，右 = 开启）。
关：岩石投影边缘是硬且带锯齿的台阶；开：边缘变成 10 px 量级的柔和过渡，而贴着岩石的根部仍是深且锐的接触影。
置 `SI_PCSS_SEARCH_SCALE 0` 可一键回到 V-20 做对比。

**性能**（`--bench-view=0`，240 帧中位数）：整帧 **1.965 → 1.976 ms**，其中 TERRAIN **0.600 → 0.626 ms**（+0.026 ms，阴影采样都在这个 Pass），
SHADOW 0.154 不变；预算 16.7 ms，余量仍在 8.4× 以上。16 点 Poisson 没变，多出来的只有半影区的 8 次 1×1 `Load`。

> 已知取舍：① 半影宽度由「遮挡体平均深度」估算，薄片遮挡（草叶、栅栏立柱）仍会有轻微光渗，这是 PCSS 的固有特性（本项目靠 4 纹素上限压住）；
> ② 边缘在静态截图里能看到轻微颗粒（16 点盘 + 每像素旋转），实际运动时被 TAA 抹平；③ 未做 blocker search 的分级采样，远级联（2 级）核本身较大，视觉效果提升不如 0/1 级明显。

## 三·三十一、第一关关卡地图重整（2026-12-30 18:50，只改 `island_01.ini`）

**为什么要改**：把 `--verify-route` 的 BFS 主路径打印出来（临时诊断，验证后删除），对着真实地形数据看，
第一关的目标链和收集物分布有四处明显不和谐：

| # | 现象（改前实测） | 为什么不和谐 |
|---|---|---|
| ① | 推石块在 `(20,-50)`：距 spawn→山顶主路径最近点 **60 m**、距岩石隘口 **162 m** | 玩家打完岩石沿西脊直上就登顶了，「推石块」却要横穿整座岛再折返；而且推 6 m 不改变任何空间关系，机制纯属打卡 |
| ② | 收集点为一条东侧大弧（x 从 −24 到 64），主线路径两侧 10 m 内 **0 个** | 主线 90 m 爬升（(-27,111) → (-27,15)）一路空跑，收集奖励全在岛的另一侧 |
| ③ | 收集段距 23 / 33 / 38 / 41 / 33 / **59 / 74** m | 最后两跳是跨岛折返，收尾拖沓；且 5→8 号点与主线终点方向相反 |
| ④ | `collect.07 (24,-46)` 距推块 5.7 m、距推块槽位 7.4 m | 两个不同目标挤在同一个镜头里互相抢注意力；出生点 10 m 内还堆了石灯、`collect.01`、码头三样 |

另外两个「只当海图图钉」的地标（东侧水井 `(75,-7)`、北岸木桥 `(36.5,-139)`）附近没有任何玩法动机，
玩家没有理由去，图钉只是噪声。

**怎么改（全部是 ini 坐标，不动代码与地形）**

| 项 | 改前 | 改后 | 依据（`--dump-world` 实测） |
|---|---|---|---|
| 推块 `1_block_01` | `(20,-50)` | **`(-25,14)`** | h=37.95、walkable=1、距主路径 2.0 m、走廊 16.5 m（在山脊拐向鸟居的弯上） |
| 推块槽位 | `(16.9,-44.9)` | **`(-22.2,8.6)`** | h=37.72、沿参道方向、行程 6.08 m ≈ 4 档、沿途陆地 100% |
| 01 海玻璃 | `(-24,138)` | `(-31,141)` | 出生点西侧潮线 h=0.47，教「地上有东西可捡」但不在去石灯的路上 |
| 02 贝壳 | `(-8,122)` | `(-30,116)` | 岩石隘口前的岩滩西侧 h=10.27 |
| 03 漂流木 | `(12,96)` | `(-31,82)` | 西脊中段 h=24.32 |
| 04 铃铛 | `(30,62)` | `(-23,52)` | 西脊上段东侧草坡 h=29.34 |
| 05 御守 | `(56,30)` | `(-31,31)` | 推块前的西侧高处 h=36.24 |
| 06 小神像 | `(64,-2)` | `(72,-10)` | 东侧水井地标西南 4 m h=18.62（地标终于有去处） |
| 07 旧铜钱 | `(24,-46)` | `(36,-133)` | 北岸木桥地标前 6 m h=1.56（同上） |
| 08 海图碎片 | `(30,-120)` | `(-3,-23)` | 鸟居前参道尽头 h=40.51，距山顶中心 9 m（在 8 m 触发半径之外）→ 登顶前最后一件 |

改后目标链变成单调的一条：**出生点 → 石灯 → 岩石隘口（破坏门）→ 西脊爬升（02~05 顺路）→ 推块（推动门）
→ 鸟居登顶（08 在门口）**，两条支线（水井 06 / 木桥 07）留给自由探索。主线五连段距 5 / 27 / 34 / 31 / 22 m。

**验证**：Release **0 warning / 0 error**（临时诊断代码已删除，`TEMP-DIAG` grep = 0）；
`--dump-world --island 1/2 --verify-route` **双 PASS**——岛 1 收集链 8/8、每段陆地覆盖率 100%、
可达格 13097 / 13109、岩石仍「距主路径 0.0 m、走廊 1.0 m ≤ 2.6 m 堵死隘口」、推块 4 档进槽 `0.00→1.60→3.20→4.80→6.08`；
`--flow-sim --island 1/2` / `--hero-check` / `--anim-sim` / `--audio-check` 全部 PASS；整帧 GPU **1.993 ms**（`--bench-view=0`，改前 1.976，噪声内）。

> 已知取舍：① 两条支线段的直线距离 111 / 128 / 117 m 是「自由探索」的代价，主线不需要走；
> ② 本轮**没有重拍实机截图**——沙箱里拿不到窗口尺寸（`GetClientRect/GetWindowRect` 均返回 0），
> 改由 `--dump-world` 的高度 / 可走性 / 走廊宽度校验来保证「不悬空、不半埋、走得到」，实机观感留待下次复测；
> ③ 岛 2 的收集物与推块位置未动（本轮只重整第一关）。

## 四、未完成（渲染/性能线 M0~M7 已收口；玩法三条路线已合入，以下按 `ROADMAP_V2.md` 排期）
| 项 | 内容 | 状态 |
|---|---|---|
| ~~M6~~ | ~~HUD 调参面板（太阳/时段/色板/Cel 阶数/雾/风/种子/后处理/水）~~ | ❌ 已取消并回退（09:18）：场景固定，不做运行时环境调参；动态天气后续再议 |
| 路线 A（M8/M9） | 玩法骨架 + 航海：`GameSession/GameInput/PlayerController/BoatController/Camera Follow + SnapFollowBehind`、上下船、航迹泡沫 | ✅ 已合入 `main`（PR #4）；**P1 已接**：`WorldRuntime` 注入、`QuerySurface` 地形查询、交互物碰撞与 `E` 触发、`FaceToward` |
| 路线 B（M10 数据/M11 多岛） | `WorldRuntime/MapBaker/Interactable/island_01·02.ini/StylePack/QuerySurface`、`--dump-world --verify-route` | ✅ 已合入 `main`（PR #3）；**P1 已接入运行时**（`Renderer` 持有 `m_world`，真实交互物/海图/事件生效） |
| 路线 C（M12 导航与界面） | 罗盘 / `[E]` 提示 / 横幅 / 屏外箭头 / `M` 海图 / 音效占位 / 中文点阵 | ✅ 已合入 `main`（PR #1）并实机确认（`--demo-ui`）；P1 起真实数据源填全（海图/提示/目标/横幅） |
| P0 止血 | V-01~V-06（见三·三） | ✅ 已完成（2026-12-27 01:45，0 warning）+ 用户实机复测确认（18:51，启动器修复后启动正常、本轮功能基本可用） |
| **P0.5 漫游镜头** | V-38~V-42：`Tab` 开关、游玩/漫游两套互斥键位、Esc 三层、移除 `C`/`toggleCameraPressed`、漫游 HUD 徽标/操作行与 F1 读数 | ✅ 已完成（2026-12-27 19:25，0 warning，冒烟通过）并获用户反馈「已正常」（含非漫游导航恢复） |
| **P1 世界运行时接线** | V-07~V-11（见三·五）：`WorldRuntime` 接入、交互物实体化+碰撞、事件语义、`NavState` 填全、`E` 触发链、码头/出生点迁西南缓滩 | ✅ 代码完成（2026-12-27 20:05，0 warning，冒烟 + 离线校验 PASS）＋ **用户实机复测通过（2026-12-28 14:12）**（石灯点灯 + 发光 + `R` 回石灯、出生/转向/上下船/驾船/海图/漫游正常；击碎岩石与推石块本轮未单独复测） |
| 第三人称转向修复（P1 补） | `PlayerController` 相机相对移动（`SetViewYaw`）+ 16/s 平滑转身 + 出生/`R` 面向岛心；Follow 相机移动中不回正（见 1j） | ✅ **已完成并获用户实机确认（`83c3c01`）**（2026-12-28 13:40，0 warning；按键注入实测四向移动/转身/回正；14:12 用户复测确认） |
| P1 修：石灯唯一化 + 发光罩（`45246e3`） | 装饰 `stone_lantern` 全部移除（水井小祠/长椅 2 改摆 `jizo`，实例 27→23）；`1_lantern_01` 迁到出生上坡 `(-20,134)`；`lantern_glow` 重做为六边形暖橙发光罩并随点灯显形（见 1k） | ✅ **已完成并获用户实机确认（2026-12-28 14:12）**：出生可见石灯 `[E] 点灯`、点亮纸窗暖橙发光、`R` 回石灯旁正常 |
| P1 修：原神式鼠标自由视角（`45246e3` + `a82a638`） | `Window` Raw Input + 游玩态持续捕获 / 海图·漫游·失焦释放；`Camera::UpdateFollow` 鼠标增量转镜头、俯仰 `[-0.30,1.35]` + 贴地抬升、步行不回正、航行 2.2 s 回正（见 1k） | ✅ **已完成并获用户实机确认（2026-12-28 14:12）**：鼠标移动直接转镜头、光标释放/捕获、航行回正正常；水平转向反向已按反馈在 `a82a638` 取反（鼠标右移 = 镜头右转），HUD 提示行 `HudKeyCam` 文案同步为「鼠标 视角」（`UiText.h`） |
| **路线 B P0 批次一**（B-13 / B-12 / B-11，见三·六） | 地标 `kind` 落库、事件 `islandId` 去硬编码 + `ObjectiveChanged` 生产者、登顶判定接线（`summit_radius / summit_requires`） | ✅ 代码完成（2026-12-28 15:05，Release 0 warning；`--dump-world --island 1/2 --verify-route` 双 PASS；探针验证「未满足前置 0 次 / 满足后恰好 1 次」）；真人整链与海图标签观感待实机 |
| **路线 B P0 批次二**（B-10，见三·七） | 推块槽位 `target` + 每档 `step`、多档推进状态机（进槽位才 `Done` → 解锁 `summit_requires`）、`Props` 逐档位移、`--verify-route` 扩槽位/到位/陆地/前置完成四项 | ✅ 代码完成（2026-12-28 15:15，Release 0 warning；`--dump-world --island 1/2 --verify-route` 双 PASS，两岛槽位各 6 m / 4 档、沿途陆地 100%）；当时未做的 0.3 s 缓动与到位音效已由批次三补上，真人推块手感待实机 |
| **路线 B B-10 收尾**（见三·八） | 推块每档 0.3 s smoothstep 缓动（逻辑/视觉进度分离、连按不跳档、落地取段终点保精度）、每档到位 `InteractableChanged(param=2)` 音效点、`--verify-route` 模拟链快进缓动、`ResetToSavePoint` 与 `LastSavePoint` 双向同步（G13） | ✅ 代码完成（2026-12-28 15:30，Release 0 warning；`--dump-world --island 1/2 --verify-route` 双 PASS；临时探针 19 项全 PASS）；真人连按 `E` 缓动手感、音效节奏、`R` 回存档点待实机 |
| P1.5 主角模型与动画 | KayKit Knight 离线烘焙 `hero.sihero`、`HeroAnim` 状态机、主/描边/阴影三 Pass 同源姿态 + 逐帧平滑法线描边 | ✅ **已完成（2026-12-29 02:30，H-01~H-09，见三·二十一）**：`--hero-check` / `--anim-sim` PASS，实机骑士正确出图；**用户复测通过（02:40，待机/走/跑/交互全部正常）** |
| P2 第一关流程 | `GameFlow` 状态机、开场运镜、石灯存档、击碎岩石、推石块、登顶结算、8 收集物、重开复位（V-19） | 🚧 **V-12 `GameFlow` 七阶段 + `--flow-sim`、V-13 顶部目标引导行已完成（2026-12-28 18:50，见三·十三）；V-14 开场运镜（3 s + 淡入 + 字幕 + 任意键跳过）、V-15 登顶结算（环绕 + 金色横幅 + 用时/收集面板 + `E` 关闭）已完成（19:22，见三·十四）**；B-09 收集物数据与拾取（17:05，见三·十一）+ 收集物可视外观（17:20，见三·十二）已完成；**V-19 重开复位与出生取景修复已完成（19:50，见三·十五）**；**V-17 落水/越界/掉出世界自动回存档点已完成（20:35，见三·十六；可选 `save.ini` 未做）**；**V-18 数据收口已完成（2026-12-29 17:15，见三·二十五：可达性 BFS + 岩石堵路校验 + 岩石挪到隘口 (-27,105) + 推块跟随 + 上船点断言）**；**V-17 可选落盘存档已完成（2026-12-29 15:56，见三·二十八）**，P2 阶段目标链（含可选项）全部收口 |
| P3~P5 画面与收口 | 赛璐璐阴影 Tier1/Tier2（软阴影、三级阴影色阶、水面接收阴影、点光）、打磨与文档（V-20~V-37） | 🚧 **P3 完成 V-20 软阴影（16:00，2.28 ms）/ V-21 级联混合（21:10）/ V-23+V-24 三级色阶与阴影色相（21:40）/ V-25 水面接收阴影（21:55）/ V-27 bias 调优（23:05）**；**P4 完成 V-28 石灯克制点光 + V-29 太阳时段随流程推进（2026-12-29 14:10）/ V-31 接触阴影补强（14:25）/ V-32 描边距离衰减（14:30）**；**P5 完成 V-33 音效可听辨 + V-34 HUD 键位文案（2026-12-29 17:20，见三·二十六）/ V-35 文档统一 + V-36 演示材料（8 张截图 + 分镜）+ V-37 合入 `main` 质量门（`0eb235d`）**；**P5+ V-43 山顶过曝修复已完成（2026-12-29 15:5x，见三·二十七，工作区未提交）**；`save.ini` 落盘存档已完成（15:56，见三·二十八）；720p / 4:3 分辨率适配已实机复测（17:08，见三·二十九）；可选 V-26（云影）/ V-30（god rays）已评估并回退（前者卡在噪声 basis、后者卡在天空不画太阳盘）；V-22（PCSS）与多岛加载仍未做 |

## 五、已知问题 / 当前局限（如实）

1. **M5b 已收尾**：23:08 四张复测确认两处回归（草/树被描黑、近景地形流纹）全部消失；首轮问题截图保留在 `docs/screenshots/M5b_review1_*.png` 作对照。后续若再调：描边灵敏度/强度、TAA 历史权重（0.90）与地形细节幅值（0.085/0.070）见 `WORKLOG.md`「M5b 可调参数速查」。
1b. **TAA 静止微抖（25 日修）**：TAA 的 16 相位 Halton 抖动在相机静止时仍逐帧循环，±0.5 px 的亚像素摆动看起来像“镜头在抖”。现在相位只在**相机运动**（未抖动 viewProj 与上一帧不同）时推进，静止即冻结，画面稳定；`T` 关掉 TAA 同样无抖动。
1c. **M6 已回退**：不提供运行时环境/画质调参面板（场景固定）；`1/2/3` 与方向键改太阳的功能一并移除，`R` 在真实玩法下为回存档点（Follow 下相机同步回角色身后）。
1d. ~~**M7 待实机演练**~~：已实机跑通（2026-12-29 13:40，`--test-device-lost` 自动重建 3 次，主角动画缓冲每次随重建重传、画面正常、日志无 ERROR）；VRAM 读数是进程本地段总量（含驱动开销），不是单资源精确值，回填见 `docs/PERFORMANCE.md` §8。
1e. **P0 已实机复测（2026-12-27 18:51 用户确认：启动正常、本轮功能基本可用）**：Release 编译 0 warning；默认 Follow 相机（Pitch 0.27/0.30、距离 6/15 m）、`E` 上/下船、`M` 开图（真实模式底图/提示为占位或「海图数据加载中」，属预期，P1 补）、`Esc` 先关图再退出、`C` 过渡期切 Orbit、`--start=boat` 出生在船上、HUD 新文案（`island.log`「中文点阵就绪: 197 个汉字 × 3 档」≤ 468）均已跑通。已知取舍：迷雾重传走 `Uploader`（内部 `EndAndWait` 阻塞等 GPU），海图打开/迷雾变化时可能有一次性 ~1 ms 级提交抖动；真实模式 `NavState` 的 `viewYaw/prompt/objective/map` 仍空（P1 V-10）；`hero` 实例被 `Props::Place()` 清空，主角是否渲染待 P1.5 H-04 修。
1f. **启动脚本已修（2026-12-27 18:45）**：P0 重写的根 bat 在 `if defined DEMO (...) else (...)` 的 `echo` 文案里带了未转义括号，cmd 解析到该处报「此时不应有 ...」直接中止（build 已完成但 exe 从未启动、无日志）→ 已去掉括号并复测通过（离线 `--dump-world` exit 0、GUI 启动后进程正常响应、日志回写）。同时启动流程改为把 `bin\` 镜像到 `%LOCALAPPDATA%\StylizedIsland\run` 再启动（项目目录内 exe 在受限会话会被拒绝启动：`exit 5`、无窗口无日志），退出后把 `island.log` 拷回 `StylizedIsland\island.log`；`timeout/tasklist/find/robocopy/powershell` 改为 `%SystemRoot%\System32` 绝对路径，避免 Git Bash 的 PATH 抢先。**18:51 用户实机确认启动正常、本轮功能基本可用**。
1g. **P0.5 漫游镜头待实机确认（2026-12-27 19:25）**：Release 编译 0 warning；沙箱启动冒烟通过（进程标题正常、响应、日志「默认相机 Follow；TAB 漫游镜头」、中文点阵 201 字 ≤ 468），但 Tab 进出漫游 / 无跳镜 / 漫游键位只动相机（角色船计时不动）/ 漫游中 `R` 不复位存档点 / `Esc` 三层 / HUD 无残影 / 720p·1080p·1440p 徽标操作行 / `--demo-ui` 下漫游 均需实机手测。已知取舍：退出漫游为瞬时原位恢复（未做 0.2~0.25 s 平滑）；漫游中 `E` 为升（不交互），`M`/交互/`R` 存档全部忽略；相机键位由 `Camera::UpdateOrbit` 直接读原始输入。
1h. **真实模式非漫游导航恢复（2026-12-27 19:45）**：……（见 WORKLOG）。**该项已由 P1 V-10 取代并填全**：`showCompass=true`、`viewYaw`=相机视线、提示（交互物/`BOARD`/`LAND`）、目标（交互物/船/岛心）、`map` 真实海图均来自 `WorldRuntime`；用户已反馈「已正常」。
1i. **P1 世界运行时接线（2026-12-27 20:05，代码完成、待实机复测）**：Release 0 warning；启动冒烟通过（`P1/V-07 世界就绪：岛 1 seed=20261224 交互物=3 海图=已烘焙`、`出生点取自岛数据：角色 (-22,149) h=0.81 walkable=1 船 (-22,151.3) depth=1.08`、`交互物实体` 3 个、`道具 GPU 缓冲：28 件网格 / 31 实例`、中文点阵 201 字 ≤ 468）；离线 `--dump-world PASS（地标 4 个）`、`--verify-route PASS`（spawn→dock 2 m、dock→summit 167 m 陆地覆盖率均 100%，light/break/push=1/1/1 模拟事件链通）；临时 BFS（0.5 m 网格 walkable 四邻域）从 `(-22,149)` 可达 210,160 格，山顶 / 3 交互物 / 4 地标全部可达（≤0.35 m，船地标 1.72 m）。**关键修复**：东岸旧 `(59.6,135.2)/(60.6,133.5)` 一带沙滩坡度 >38° 整段 `walkable=0`（角色出生即卡住），码头/出生点/`boat_01` 迁至西南缓滩；`PlaceAt` 船头朝外海防起步即搁浅；船实例全模式跟随 `BoatPose`；`Props::Place()` 不再清 `hero` 实例。**已知未做/取舍**：推石块 0.3 s 缓动与到位音效（**→ 2026-12-28 15:30 已补，见三·八**）；`ResetToSavePoint` 的 `m_saveX/Z` 与 `LastSavePoint` 双向同步（**→ 15:30 已补**）；石灯仅 `(79,-7)` 1 个可交互实例；`--island 2` 仍 clamps 到首岛（多岛未做）；`--start=boat` 新码头出发向深水航行已获用户确认（2026-12-28 14:12）；`1_rock_01` 击碎岩石与 `1_block_01` 推石块本轮未单独复测。**→ 2026-12-28 14:12 用户实机复测通过（「目前你说的我都能验证了」）。**
1j. **第三人称角色转向修复（2026-12-28 13:40，用户反馈「角色只能朝一个方向前进」）**：根因在 `PlayerController::Update`——移动方向用角色自身 `m_yaw` 旋转输入，而 `m_yaw` 只在 `FaceToward`（交互）时变化，平时恒为初始值：结果 W/S 沿世界固定轴前后、A/D 只是横移、角色永不转身。改为主流第三人称做法：① **相机相对移动**：`SetViewYaw(NavState.viewYaw)`（Renderer 每帧相机更新后写回、启动时写入首帧），`viewYaw` 为相机视线水平朝向，`forward=(sin v, cos v)`、`right=(cos v, -sin v)`（LH），W 朝屏幕里、A/D 朝画面左右、S 朝镜头回来；② **平滑转身**：期望朝向 `atan2(dirX, dirZ)` 以 16/s 指数趋近（最短弧、帧率无关；90°≈0.12 s、95% 的 180°≈0.19 s），被坡度/障碍挡住也转向推动方向；③ **相机回正**：步行态只在没有移动输入时回正到角色背后（停步/站立/交互后），移动中不自动回正——否则"相机追角色朝向"会反馈进相机相对输入，按住 A/D 变成自激绕圈（原神/巫师3 移动时镜头也不自动跟转）；④ 出生与 `R` 重置后面向岛心（`SnapFollowBehind` 后相机在背后，开局正对岛与上山方向；旧默认 yaw=0 朝 +Z 外海）。验证：Release 0 warning；临时 `SI_PROBE_MOVE` 探针 + Python `ctypes PostMessage` 注入按键（已删探针）实测：初始朝向 ≈ 岛心方向（yaw 2.995）；D → 位移方向 = 相机右 `(-0.989,-0.1465)`、朝向平滑转到目标 `-1.718`；停步后 `viewYaw` 收敛到角色朝向（相机回正）；W → 沿相机前 `(-0.961,-0.276)`、yaw 不变；A → 按相机左 `(0.276,-0.961)` 移动、yaw 跨 ±π 最短弧转到 `2.863`；S → 朝镜头 `(-0.138,0.990)` 走、180° 转身到 `-0.139`。已知取舍：角色位移沿期望方向立即结算（朝向只做视觉转身，无侧滑/延迟），无加减速惯性；~~无鼠标常驻视角锁定（RMB 拖拽环视仍可用，松开/停步后自动回正）~~ → 已由 1k 的原神式鼠标自由视角取代（步行不再自动回正）；`--demo-ui` 仅演示 UI，不写 `viewYaw`。**→ 用户实机确认（2026-12-28 14:12）：相机相对移动 + 平滑转身手感正常；其中「停步回正」已由 1k 的原神式自由视角取代（步行不再自动回正）。**
1k. **石灯交互修复 + 原神式鼠标自由视角（2026-12-28 14:10，用户反馈「图中右边那个是石灯吗？无法交互」与「镜头要随鼠标移动转动，类似《原神》」）**： **① 石灯**——用户截图右侧红帽小物其实是 `jizo`（地藏）装饰，不是石灯；真正的石灯（唯一可交互 `1_lantern_01`）原先在 `(79,-7)` 水井旁远离出生点，而 `Props::Place()` 又摆了 7 个同款外观的装饰 `stone_lantern`（鸟居两侧 ×2、小祠旁、长椅旁等），按 `E` 无反应 → 玩家「找不到 / 误认 / 交互不了」。修复：删除全部装饰石灯实例（保留 `rng.Unit()` 消耗保持后续随机序列不变，道具 GPU 实例 27→23；水井小祠旁改为 `jizo`），`1_lantern_01` 迁到出生点 `(-22,149)` 朝岛心上坡约 15 m 的主路径旁 `(-20,134)`（h=4.65，BFS 验证可达）；`lantern_glow` 由「小方块+偏移」改为六边形发光罩（`kR=0.218`、`kY0=1.095`、`kY1=1.485`，贴合灯体纸窗六面，`extra.emissive=1`，HDR 色 `(1.7,1.05,0.40)` 过 bloom 阈值），`SetupInteractables` 让发光罩与灯体同位置同缩放 `scale=0` 待机，`SyncInteractables` 点亮后 `scale=1.45` 显形。**② 镜头**——`Window` 注册 Raw Input（`RegisterRawInputDevices` hwndTarget=主窗口；`WM_INPUT` 过滤 `MOUSE_MOVE_ABSOLUTE`，`OnMouseDelta(lLastX,lLastY)`），新增 `m_activeCapture/m_dragCapture/m_focused` + `ApplyMouseCapture()`：游玩态持续捕获（`ShowCursor(FALSE)` + 居中 `SetCursorPos`），`SetCaptureEnabled(false)`（海图/漫游）与 `WM_KILLFOCUS` 强制释放；`Camera::UpdateFollow` 去掉 `m_returnTimer/m_wasRMBHeld/m_followMoving`，改读 `input.MouseDeltaX/Y`：`m_followYaw -= dx*kFollowYawPerPixel`、`m_followPitch = clamp(+dy*kFollowPitchPerPixel, -0.30, 1.35)`、`m_mouseIdle` 计时，仅航行且鼠标空闲 ≥2.2 s 才以 2.5 rad/s 回正到 `headingYaw+π`；`ClampFollowPitchToGround` 最多 10 次把镜头抬到 `max(terrain, 0)+0.35` 之上；`Renderer::WantsMouseLook()`（`!IsMapOpen() && !RoamMode()`）由 `main.cpp` 每帧 `window.SetActiveCapture()` 驱动。验证：Release 0 warning；离线 `--dump-world PASS` / `--verify-route PASS`；三种启动冒烟（默认 / `--start=boat` / `--island 2`）alive、exit 0、无 ERROR/WARN，日志「Raw Input 鼠标已启用」；沙箱内 `SendInput` 鼠标注入实测 camYaw 2.993→2.609（右移 120 px）→ pitch 0.270→0.526（下移 60 px）→ 左移回移，`W/D` 仍相对 viewYaw 移动且相机不回正；GDI 截图确认出生朝岛心见石灯与 `[E] 点灯`、按 `E` 后六扇纸窗暖橙发光。**已知取舍**：相机只做「高度场贴地抬升」简化碰撞（不做墙体/树干避让）；步行镜头完全不自动回正（纯 PC 派）；灵敏度按 1080p 一屏约 180° 估计的初值，待实机手感确认；`--island 2` 仍加载首岛（原型，P1 范围外）。**14:12 追加**：用户实机确认其余项正常，但水平转向反了 → `Camera.cpp` `UpdateFollow` 改 `m_followYaw += dx * kFollowYawPerPixel`（原 `-=` 符号写反；俯仰与 Orbit 漫游未动），Release 0 warning、冒烟通过，待用户再确认。**待用户实机复测**：出生上坡见石灯可按 `E` 点亮发光、`R` 回石灯旁；对红帽地藏/其他装饰按 `E` 无反应属正常；鼠标移动直接转镜头、俯仰到底不穿地、滚轮缩放；`M` / `Tab` / Alt-Tab 失焦后光标释放、回来自动重新捕获；`--start=boat` 航行鼠标停 2.2 s 后镜头回到船尾。**→ 用户实机复测通过（2026-12-28 14:12，「目前你说的我都能验证了」）；唯一反馈水平转向反了，已按 `a82a638` 取反（`m_followYaw += dx·k`，鼠标右移 = 镜头右转），其余（石灯点灯发光、`R` 回石灯、鼠标自由视角、海图/漫游/失焦光标释放、航行回正、地藏无反应）均确认正常。**
2. 相机默认 Follow 跟拍：**原神式鼠标自由视角（2026-12-28 14:10 起）**——游玩态光标常驻捕获（隐藏 + 居中），移动鼠标直接转镜头无需右键，俯仰 `[-0.30, 1.35]`（约 -17°~77°），向上看相机贴地/入水会自动抬回；步行镜头不回正，航行鼠标停 2.2 s 后回正船尾；滚轮推拉；开海图 / `Tab` 漫游 / 失焦 / 非前台时自动释放光标。`Tab` 漫游镜头切 Orbit 自由相机（WASD 平移 / Shift 加速 / Q 降 E 升 / 拖拽旋转 / 滚轮推拉 / R 复位机位 / Tab 或 Esc 返回），`C` 切相机已移除；**没有手柄支持**。灵敏度/俯仰速率常量为 `Camera.cpp` 的 `kFollowYawPerPixel 0.0032`、`kFollowPitchPerPixel 0.0026`、`kFollowBoatRecenterDelay 2.2`。
3. 小船已可驾驶（路线 A：推进/舵/惯性/靠岸上下船/尾迹泡沫）；`WorldRuntime` 接入后已无真实交互物与事件缺口（P1 V-07~V-11 已完成并获用户实机确认）；`waterFx` 仍只有单个船位泡沫环 + 尾迹。
4. **仍只加载单岛（日式神社岛）**：`island_02` 仅离线校验原型；`--island/--style` 已注入 `GameSession` 但地形/风格固定首岛默认；海图/罗盘已用真实数据（P1），收集物数据/拾取/可视小物件已完成（B-09 + 17:20），**第一关目标链已由 `GameFlow` 接管（V-12/V-13，18:50）**，**开场运镜 / 登顶结算 / 重开复位均已完成（19:22 / 19:50）**——**P2 项已全部收口**（V-18 数据收口 2026-12-29 17:15 完成，见三·二十五；落盘存档 V-17 可选版亦已完成 15:56，见三·二十八）；`R` 未通关时回存档点、**通关后整关重开**，进度已落盘到工作目录 `save.ini`（启动器与 `island.log` 一起拷回 `bin\`），重开会删档；**720p/4:3 已实机复测（三·二十九），1440p 受本机 1080p 显示器限制仍未取得实机图**。
5. 远海 / 掠射角 / 草簇 / 细高光已由 M5a 多尺度涌浪 + M5b TAA 与全屏描边处理；**地形细节法线在默认 400 m 机位基本看不见**（按像素足迹淡出，拉近才出现），这是设计如此。
6. 音效为代码合成（不是音频素材文件）：V-33 起为 44.1 kHz、13 种按事件区分的音色（钟声 / 碎石噪声 / 石面摩擦 / 水花…），统一归一化 + 首尾淡入淡出，XAudio2 双声部轮转防切断爆音；无声卡/老系统退到 winmm（同时只播一条），再退静默。无本地化/菜单界面、无设置界面；**没有运行时环境调参/动态天气**（M6 已取消，场景与光照固定，只有 O/B/N/T 四个对比开关）。
7. 俯视 86° 这类极端检查角不是游戏视角，只做了对比度压低，不做完整适配。
8. 性能数据只在 RTX 3060 Laptop / 1920×1080 / Release 下测过（M7 数据，含新叠层的实测待回填）；其他显卡未测。
9. **路线 B P0 批次一（2026-12-28 15:05）的验证边界**：Release 编译 0 warning；`--dump-world --island 1/2 --verify-route` 双 PASS；GUI 启动冒烟无 ERROR；登顶判定用临时探针（`SI_PROBE_SUMMIT=reach|done`，验证后删除并重编）实测「前置未完成传送到山顶 0 次触发 / 前置全完成恰好 1 次」，逻辑闭环成立。**未实机验证**：真人点灯→击碎→推块→上山后的登顶横幅与音效、海图 4 个地标标签的观感（`torii=神社 / well=泉水 / bridge=木桥 / boat=码头`）、`ObjectiveChanged`「目标已更新」横幅节奏。已知取舍：山顶只发 `SummitReached`（不发 `ObjectiveChanged`，避免连播两条横幅）；`boat` 与 `pier` 同映射「码头」（C 的 `kLandmarkTags` 没有「船位」标签，岛 02 会出现两个「码头」）；`R` 重置不会清 `m_summitReached`（已登顶状态保留）。**范围约束**：B-09 收集物、`NavState` 收集字段（契约 RFC）、`GameContract.h` 均未动；本轮未提交。
10. **路线 B P0 批次二 B-10（2026-12-28 15:15）的验证边界**：Release 0 warning；`--dump-world --island 1/2 --verify-route` 双 PASS——两岛推块槽位各 `6.0 m / 4 档`、槽位 `h=32.70 / 45.13`、沿途 1 m 抽样陆地 100%，`--verify-route` 的模拟链日志逐档可见（`0.00 → 1.60 → 3.20 → 4.80 → 进槽位`）且「整链后 `summit_requires` 全部 Done」检查无 FAIL；GUI 启动冒烟无 ERROR。**未实机验证**：真人连按 4 次 `E` 推块的手感（石块逐档位移的观感、玩家是否需要跟着走、按 `E` 时的朝向）、石块进槽位后上山恰好触发一次登顶横幅、每档占位音效是否偏吵。已知取舍：~~未做 0.3 s 缓动（每档瞬时位移）~~ **→ 已由 15:30 收尾补上（见三·八 / 第 11 条）**；推行方向固定为「起点→槽位」直线，不做绕障；`R` 重置不会让石块回起点（`m_pushDist` 只在 `BuildIslandCpu` 重建时清零）。**范围约束**：`GameContract.h` 零改动，B-09/多岛/风格包未动；本轮未提交。
11. **路线 B B-10 收尾（2026-12-28 15:30）的验证边界**：Release 0 warning；临时探针（`%TEMP%\si_probe`，`cl /utf-8` 直编 `Interactable.cpp + Log.cpp + probe`，跑完已删）19 项全 PASS——按下 `E` 瞬间视觉位置不动、0.15 s 中间态 0.80 m、0.30 s 精确 1.60 m；缓动中连按 3 次逐帧单调不回退、60 fps 单帧位移 ≤0.133 m、最终精确落在 6.000 m 且 `Done`；4 档各 1 次 `InteractableChanged(param=2)`、整链只 1 次 `ObjectiveChanged`；`LastSavePoint` ↔ `SetSavePoint` 双向一致。离线 `--dump-world --island 1/2 --verify-route` 双 PASS（±0.05 m 槽位校验未破）；GUI 8 s 冒烟到「渲染器初始化完成」、无 ERROR。**未实机验证**：真人连按 `E` 的缓动手感（0.3 s/档、连按变成「排队走完」是否自然）、每档 `BlockPushed` 是否偏吵、`R` 回石灯/出生点的观感。已知取舍：缓动属表现层（逻辑进度立刻前进），玩家贴着石块推会「走一步停一下」，未做玩家跟随（**→ 2026-12-29 17:15 V-18 已补，见三·二十五**）；音效点从「按下 `E`」改到「每档落地」；`R` 仍不清 `m_pushDist`。**范围约束**：`GameContract.h` 零改动；本轮未提交。
12. **路线 B B-09 收集物（2026-12-28 17:05）的验证边界**：Release 全量重建 0 warning；`--dump-world --island 1/2 --verify-route` 双 PASS——岛 1 8 点 `h = 2.88 / 14.90 / 25.92 / 33.23 / 22.27 / 24.16 / 28.71 / 4.87`、岛 2 `h = 5.30 / 8.78 / 17.19 / 25.54 / 31.89 / 35.81 / 43.87 / 46.72`，全部 `walkable=1`；`收集链模拟：spawn→8 点，拾取 8 / 8 个，事件 param 1..8 连续`，段间陆地覆盖率 100%。**未实机验证**：真人沿路线走一圈的横幅节奏（每点一条「收集 n / 8」+ `Sfx::Collected`）、`R` 重置后已收集点不复活的观感。已知取舍：**无可视小物件**（地上看不到收集物，只有逻辑与横幅，模型留给 P2 V-16）**→ 已由 17:20 补齐，见第 13 条**；自动拾取不需要按 `E`；收集进度只在内存、无落盘；`NavState` 未加收集字段（按约束不改契约）。**范围约束**：`GameContract.h` 零改动；本轮未提交。
13. **收集物可视外观（2026-12-28 17:20）的验证边界**：Release 全量重建 0 warning / 0 error；`--dump-world --island 1/2 --verify-route` 双 PASS；GUI 日志 `收集物 Pass 就绪：8 件低模（525 三角...）`（运行时 DXC 编译 `Prop.hlsl` 四个入口通过），HUD 整帧 GPU **2.07~2.34 ms**；实机拾取链日志 `B-09 收集 1_collect_01「海玻璃」进度 1/8` → `[FX] 收集物拾取 @(-24.0, 3.6, 138.0)：金色闪屑 12 颗`，后续 `02 贝壳 / 03 漂流木 / 04 铃铛 / 07 旧铜钱` 同链路正常、无 ERROR。**未实机验证**：8 件造型/配色/描边粗细的近景观感（沙盒截图均为远景，只确认了耗时与拾取链路）、缩没 0.22 s 与金色闪屑的手感是否偏快。已知取舍：收集物不进 CSM 阴影贴图；闪屑复用金色小碎晶、不用尘土；造型按收集点下标 0..7 固定映射；`GameContract.h` 零改动。**范围约束**：本轮未提交。
14. **P2 主干 V-12 + V-13（2026-12-28 18:50）的验证边界**：Release 全量重建 exit 0、**0 warning / 0 error**；`--flow-sim --island 1/2` 均 `结果: PASS`（25 项：目标点 = 交互物当前位置、石灯/岩石各 1 次 `E`、石块 4 档到槽、登顶触发 `CLEARED`、上船 `EPILOGUE`、`param` 1..6 连续、终态 30 帧不回退）；`--dump-world --island 1/2 --verify-route` 双 PASS；GUI 冒烟（快捷方式 + `explorer` 代启）窗口正常、日志无 ERROR、顶部出现「当前目标 : 点亮石灯」、整帧 GPU 3.18~3.27 ms（出生点近景 + F1 展开取景）。**未实机验证**：真人走完「点灯 → 击碎 → 推 4 档 → 登顶」时目标行文案切换与罗盘菱形/屏外箭头/海图目标是否逐段同步；**720p / 1440p 未取到实机图**（本机窗口未真正缩放，HUD 仍报 1920×1080），只按 `s = min(W/1920, H/1080)` 等比公式与 `W-140s` 缩字保护核对。已知取舍：~~`Intro` 固定停 2.5 s~~ **→ 已由 19:22 的 V-14 改为 3 s 运镜**、`Cleared→Epilogue` 以「上船」触发（保留）、`GameFlow` 无 `Reset()`（阶段不可回退）、`R` 不动流程阶段。**范围约束**：V-14 / V-15 / V-19 当时未做（V-14/V-15 见第 15 条）；`GameContract.h` 零改动；本轮未提交。
15. **P2 主干 V-14 + V-15（2026-12-28 19:22）的验证边界**：Release 全量重建 exit 0、**0 warning / 0 error**（`warning|error` grep 计数 0）；`--flow-sim --island 1/2` 双 `结果: PASS`、`--dump-world --island 1 --verify-route` `结果: PASS`（本机 `git` 不在 PATH，改动只留工作区，未提交）；GUI 实机（快捷方式 + `explorer` 代启，`PrintWindow` 取整窗截图）：① 开场早期镜头在远海高处俯看全岛、字幕三行可读、**罗盘/目标行/[E] 提示全部隐藏**，2.6 s 已推到角色背后；② 按 `W` 跳过 → 日志 `[V-14] 开场运镜跳过（任意键）` 与 `流程阶段 → TO_LANTERN` 同毫秒，画面直接是正常游玩视角（罗盘 + 「当前目标 : 点亮石灯」+ `[E]` 提示恢复），**不产生位移**；③ 临时探针把「开场结束」直接接到结算演出（验证后已删除重编，`TEMP-DEBUG` 残留 grep = 0）：金色横幅「第一关通关」+ 面板（`00 分 00.7 秒` / `0 / 8` / `未点亮` / `[E] 关闭 - 之后可上船离岛`）排版正常、镜头环绕；按 `E` 后 `[V-15] 结算面板关闭` → `结算结束：回到可控` **间隔 0.552 s**，面板与横幅消失、导航件恢复。**未验证**：真人从山顶触发结算（本轮用临时探针替代登顶）、结算后面板上船是否顺畅、720p/1440p 下字幕条与面板的排版（只按 `s = min(W/1920,H/1080)` 等比与窄屏缩字核对）；出生点船帆/近景遮挡属既有取景问题（码头距出生点 2.3 m），未改。已知取舍：结算不动阶段机（结束仍是 `Cleared`，上船才进 `Epilogue`）、结算期间只吃 `E`、开场期间 `Tab`/`M` 被忽略。**范围约束**：`GameContract.h` 零改动；V-19 未做；本轮未提交。
16. **P2 V-19 重开与状态复位 + 出生取景（2026-12-28 19:50）的验证边界**：Release **全量重建**（`/t:Rebuild`）exit 0、**0 warning / 0 error**；`--flow-sim --island 1/2` 双 PASS，重开段 9 项断言（阶段回 `INTRO`、用时/计时清零、收集 0/8、`SummitReached` 清除、存档点清除、交互物回初始、石块回起点、迷雾/地标回初始）+ 二轮重走 8 项（`TO_LANTERN` → 三阶段 → `CLEARED` → `EPILOGUE`、6 条 `ObjectiveChanged` 复现、8 个收集点可重拾）；`--dump-world --island 1/2 --verify-route` 双 PASS（新增「出生点距码头 > 船体包围盒 + 玩家半径」断言：岛 1 8.30 m、岛 2 18.99 m；岛 1 出生点 `h=3.08 walkable=1`，spawn→dock 陆地覆盖率 100%）。GUI 实机：快捷方式 + `explorer` 代启，开场落点不再被船帆遮挡（截图见验收清单）。**未验证**：真人从结算面板按 `R` / 通关后按 `R` 的整关重开（本轮以 `--flow-sim` 覆盖逻辑链 + 实机启动取景确认）；重开时推块缓动中的极端时序；720p/1440p 下结算面板新文案排版（只按 `s` 等比核对）。已知取舍：`R` 语义按 `Cleared()` 分流；重生点后撤后出生瞬间不在上船半径内（沿滩走到船边按 `E`）；重开不重建地形/资产、只清进度。**范围约束**：`GameContract.h` 零改动；本机 `git` 不在 PATH，改动只留工作区、未提交/未推送。
17. **P2 V-17 落水/越界/掉出世界重生（2026-12-28 20:35）的验证边界**：Release **全量重建** exit 0、**0 warning / 0 error**；`--flow-sim --island 1/2` 双 PASS（新增 7 条 V-17 断言：岸边 0.35~0.60 m 波动不触发、1.10 m 持续 0.35 s 触发 `WATER`、0.8 s 豁免不重复、重生目标 = `LastSavePoint`、灯位避让 1.4 m、`BOUNDS`/`VOID` 且 `VOID` 优先）；`--dump-world --island 1/2 --verify-route` 双 PASS；GUI（快捷方式 + `explorer` 代启，`PostMessage` 注入）实测：出生点向海走触发 `[V-17] WATER (-23.4, y=-1.95, 152.1)` → 0.552 s 后回出生点；点亮石灯后落水回 `(-19.8, 132.6)`，与按 `R` 完全一致。**未验证**：越界/掉出世界在正常地形不可达（作为安全网，仅离线断言覆盖）；大于 2 m 的落崖仍按原规则阻挡；表现只有下沉 + 镜头轻晃，无水花/音效；720p/1440p 未取实机图。已知取舍：入水只放行「朝下、单步 ≤2 m」的小落差；可选 `save.ini` 未做。**范围约束**：`GameContract.h` 零改动；本轮未提交、未推送。

## 六、给组员的上手建议

- 先看本文件 → 再翻 `README.md` 的截图和 §6 实测数据 → 要改代码前必读 `docs/COLLABORATION.md`（Pass 布局、`PerFrameConstants` 偏移与双端 `static_assert`、根签名、PostPass 的 9 张 RT 与描述符表）。
- 改水面：只动 `shaders/Water.hlsl`，先跑离线预览脚本（`%TEMP%\si_farwater_sim.py`）再实机；`docs/WORKLOG.md`「M5a 远景海面复核」有可调参数速查。**不要**用 `line` 当变量名（HLSL 保留字），**不要**把远处噪声白浪的阈值边宽按足迹放宽（会成大块浅色糊斑），**不要**用波高等值线画白沫（会闭合成长圆环）。
- 改渲染常量：`src/render/FrameConstants.h` 与 `src/scene/SharedTypes.h` 两端必须同步（有 `static_assert` 校验 offset/size）。
- 新增着色器入口：先用 DXC 离线校验（`vs_6_5 / ps_6_5` 与 `6_0` 各一遍），再编译 Release。
