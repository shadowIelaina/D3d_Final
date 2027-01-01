# StylizedIsland（风之屿）

原生 **D3D12 + SM 6.x / DXC** 从零手写的程序化海岛 Demo，画风以《原神》式二次元风格化渲染为底色
（明快高饱和色板、Cel 色阶 + 收敛高光块、冷蓝紫阴影、暖色边缘光、蓬松卡通云、清澈分层海水、克制细描边），
**M4.5 起融合《塞尔达传说：风之杖 HD》方向**：卡通动态海水（Voronoi 泡沫格网 + 深蓝暗环、Cel 涌浪色带、顺风白浪、
岸线同心泡沫环、小船泡沫环）与圆润夸张的道具比例（见 `docs/PLAN.md` §8）。

- **交接速览**：已完成 / 未完成 / 如何运行 / 已知问题 / 下一步，见 [docs/STATUS.md](StylizedIsland/docs/STATUS.md)（可直接转给组员）。
- **零第三方依赖**：仅 Win32 + D3D12 + DXGI 1.6 + DXC；数学用系统自带的 DirectXMath；
  不用 DirectXTK / ImGui / d3dx12.h / D3D12MA，HUD 用自绘位图字体（内嵌 ASCII 5×7 点阵 + 运行时 GDI 宋体
  12/16/24 px 中文点阵，界面文案集中在 `src/ui/UiText.h`）。
- **程序化生成**：地形、splat、色阶 LUT、植被、小帆船全部代码生成；M4 的和风地标道具取自本地
  `资源/场景素材/` 的 SakuraRally（MIT）与 Quaternius（CC0）低模，由 `tools/bake_props.py` 离线烘焙成
  `assets/props.siprop`（纯色 + 顶点 AO，无贴图管线），不下载任何东西。素材来源与许可见 [docs/ASSETS.md](StylizedIsland/docs/ASSETS.md)
  （主角改用 KayKit Knight 的方案见 [docs/PLAN_HERO.md](StylizedIsland/docs/PLAN_HERO.md)，模型与许可已归档 `StylizedIsland/tools/hero_src/Knight.glb` + `assets/licenses/KayKit_Adventurers_LICENSE.txt`，**已按 H-01~H-09 全部落地**）。

> **当前阶段（最后更新：2026-12-30 18:50）**：**第一关关卡地图重整（只改 `island_01.ini` 数据）**——把 `--verify-route` 的主路径打印出来对着数据看，改掉四处不和谐：① **推石块 `(20,-50)` → `(-25,14)`**（原位置距主路径最近点约 60 m、距岩石隘口 162 m，等于迫使玩家横穿整岛打卡；新位置贴主路径 2 m、在山脊拐向鸟居的弯上，槽位 `(-22.2,8.6)` 沿参道方向 6.08 m ≈ 4 档），目标链自此是「岩石隘口（破坏门）→ 西脊爬升 → 推块（推动门）→ 鸟居」；② **8 个收集点重排**——原来 8 点全在岛东侧一条弧上（主线 90 m 爬升一个都没有、最后两跳 59/74 m 跨岛折返），现在 01~05 沿主路径两侧 4~9 m（段距 5/27/34/31/22 m），06 挪到东侧**水井**地标旁、07 挪到北岸**木桥**前（两个原本只是海图图钉的地标终于有去处），08「海图碎片」放到鸟居前参道尽头。验证：Release **0 warning / 0 error**；`--dump-world --island 1/2 --verify-route` 双 PASS（8/8 收集链、每段陆地 100%、岩石仍 1.0 m 堵死隘口）；`--flow-sim` / `--hero-check` / `--anim-sim` / `--audio-check` 全 PASS；整帧 GPU **1.993 ms**。详见 [docs/STATUS.md](StylizedIsland/docs/STATUS.md) 三·三十一。此前（2026-12-29 17:4x）：**P3 V-22 PCSS 真半影**——`SampleCascade` 第 3 段加 8 方向 blocker search，半影宽度 = 接收面到遮挡体的光向距离 × `SI_PCSS_LIGHT_SIZE(0.16)`，clamp `[0.75, 4]` 纹素后喂原 16 点 Poisson（贴地遮挡硬、悬空遮挡软），`SI_PCSS_SEARCH_SCALE=0` 可回退 V-20；整帧 1.965 → **1.976 ms**，A/B 证据 `docs/screenshots/V22_pcss_before_after.png`。此前（2026-12-29 17:20）：**本轮四项工作已完成、待提交**：① **P5+ V-43 山顶正午过曝修复**——根因是地形 `roughness≈0.55` 让风格化高光块在「平地 + 正午俯视」的镜面几何下铺满全屏（实测高光加性 0.30 ≈ 直射 0.45），地面被 ACES 压成白纸；改法：地形 roughness 兜底 0.95、裸岩/沙/高海拔草 albedo 各收一档、`StylizedShade` 合光后加 C1 指数软膝（`SI_HIGHLIGHT_KNEE 0.62`，档间仍是硬边）；同机位「亮度 ≥240 的像素 80.2% → 0%」，最大 255 → 214，均值 216 → 162，整岛/码头机位无回归。② **V-17 可选 `save.ini` 落盘存档**——进度写工作目录 `save.ini`（启动器与 `island.log` 一起拷回 `bin\`）：`island / stage / elapsed / 每个交互物状态与推块行程 / 收集掩码 / 存档点`，交互或收集变化后节流 0.8 s 落盘（先写 `.tmp` 再改名），启动第一帧读档并站回石灯旁，**通关后 `R` 整关重开会删档**；读档不发 `ObjectiveChanged`（不刷横幅）。③ **分辨率适配复测**——新增 `--resize=WxH` / `--no-hud`：1280×720 实机通过（无拉伸、HUD 正常、1.37 ms），1024×768（4:3）可用（横向视野变窄属正确行为），1440p 受本机 1080p 屏限制仍未取图。④ **V-26 云影 / V-30 god rays 评估后回退**（前者卡在 `Noise.hlsl` 噪声在该坐标下退化、后者卡在天空不画太阳盘），代码已还原、文档留结论避免重复踩坑。验证：Release **0 warning / 0 error**，整帧 GPU **1.965 ms**（预算 16.7 ms），`--audio-check` / `--hero-check` / `--anim-sim` / `--flow-sim` / `--verify-route`（双岛）全 exit 0。此前（18:00）：**P5 收口完成并已提交 `main`（`0eb235d`）**：**V-35 文档统一**（`STATUS` / 本文件 / `DEMO_SCRIPT` / `PERFORMANCE` / `WORKLOG` / `COLLABORATION` / `ROADMAP_V2` 全部按「第一关可完整通关」的口径对齐，`DEMO_SCRIPT` 按真实关卡数据重写）；**V-36 演示材料**（`docs/screenshots/P5_demo_01~08` 共 8 张：开场落位 / 石灯点亮 / 隘口岩石 / 击碎碎石 / 海图 / 整岛远景 / 码头海面 / 720p 缩放 + 3 分钟分镜 S1~S9；推石块特写与登顶结算 2 张待真人补拍）；**V-37 质量门全过**（0 warning；默认机位 **1.943 ms**、整岛远景 2.190 ms、O/B/N/T 16 组组合 1.680~1.959 ms、`--test-device-lost` 重建 3 次无 ERROR、7 项离线自检全 exit 0）。此前（17:30）：**V-33 音效可听辨 + V-34 HUD 键位文案完成**：① **V-33**——`src/audio/Audio.cpp` 合成器重写：22.05 kHz → **44.1 kHz**、浮点混音后统一归一化；四类生成器（扫频单音 `AddTone` / 非谐分音钟声 `AddBell` / 截止频率扫动的低通噪声 `AddNoise` / 收尾归一化 + 首尾淡入淡出 `Finalize`），**13 套事件音色按语义区分**（点灯 = 火苗起势 + C5/G5/C6 暖钟、击碎 = 低频闷响 + 宽带碎裂 + 三次碎屑、推石块 = 窄带石面摩擦 + 低频滚动、收集 = A6 金属小叮、登顶 = 五音上行 + 大三和弦长尾、UI 开合 = 上下行二音、上船/下船 = 水花与船板、发现新岛 = 四音上行、存档/目标 = 柔和两音）；**防爆音三处**——端点强制 2/6 ms 淡入淡出、峰值统一归一化到 0.72（−2.8 dBFS）、XAudio2 每音色改 **2 条声部轮转**（旧波形自然收尾，不再半途 `Stop` 切断）；新增 **`--audio-check`** 离线自检（不初始化声卡）：13/13 OK（峰值 0.72 / 首尾样本 0 / 无满幅样本 / 最大相邻跳变 ≤ 0.56 / 直流 ≤ 0.002）。② **V-34**——F1 面板标题改「赛璐璐海岛 · 卡通阴影 + TAA + 描边 + SSAO + 泛光 + ACES」、`HudKeyCam` 补「E 交互（含上船·下船）」并去掉 `R` 的误导括注、`HudKeyMisc` 补 `F9 重建设备`、**新增「音效 : xaudio2」后端读数行**、窗口标题去掉过期的 M5（改「风之屿 · 神社之岛（第一关）」）；实机 1080p 截图逐行核对 22 行全部在框内、长按键行不溢出。验证：Release **0 warning / 0 error**；`--audio-check` / `--hero-check` / `--anim-sim` / `--flow-sim --island 1/2` / `--dump-world --island 1/2 --verify-route` 全 PASS；整帧 GPU **1.938 ms**（预算 16.7 ms）。此前（17:15）：**P2 最后一项 V-18 关卡数据收口完成 + P4 已全部收口（未提交，改动留在工作区）**：① **V-18**——`--verify-route` 新增 **2 m 网格走路可达性**（地形按 `QuerySurface` 口径栅格化 192×192 + 8 邻接 BFS，硬校验山顶 / 3 个交互物 / 8 个收集点 / 推块槽位 / 上船点都从出生点走得到）与**岩石「堵路」硬校验**（距主路径 ≤ 3 m，再量所在走廊宽度：≤ 岩石+玩家直径 2.6 m = 堵死隘口）；据此把岛 1 岩石从 `(30,60)`（**距主路径 57 m，玩家不碰它也能上山**）挪到隘口 **`(-27,105)`**（走廊 **1.0 m**），岛 2 岩石同规则挪到 `(-65,53)`；顺带清两条体验债：**推块时玩家跟随**（`PlayerController::Nudge` 把石块每帧位移补给玩家，只在「贴石块 + 在推动轴后方」时生效，实测 4 档连贯进槽、玩家始终距石块 2.5 m）与**上船点断言**（出生点保持 `(-22,143)`，校验码头 2.6 m 内存在走得到且水深 ≤ 0.65 m 的上船点，实测 2.51 m / 干脚）；交互物碰撞半径 `0.55/0.95/0.70` 去硬编码。② **P4 收口**——V-31 接触阴影补强（主角脚下跟随暗斑 + 岩石/石块底暗边 + SSAO 收窄）与 V-32 描边距离衰减（40 m 内全强度 → 320 m 降至 45%，透明穿帮目检通过）。验证：Release **0 warning / 0 error**；`--dump-world --island 1/2 --verify-route` 双 PASS，`--flow-sim`、`--hero-check`、`--anim-sim` 全 PASS；整帧 GPU **1.951 ms**（预算 16.7 ms）。此前 14:10（**P4 氛围第一步 V-28 石灯克制点光 + V-29 太阳时段随流程推进完成（改动留在工作区）**：① **V-28**——`PerFrameConstants` **672 → 704 B**（`pointLightPosRadius` / `pointLightColorIntensity`），`StylizedLighting.hlsl` 新增 `LanternFill`：石灯点亮后只有 **1 盏**低强度暖光（半径 6 m、强度 1.0、暖橙），**只做加性环境染色**（不查 Ramp 色阶、不另算阴影、wrap 半兰伯特），因此不会切碎硬边色阶（文章「多光源打架」坑）；未点亮时强度 0、着色器整段跳过；`StylizedShade` 多一个 `worldPos` 参数（Terrain/Prop/Vegetation/Debris 四个调用点同步），自发光灯罩用 `pointFill = 0` 退出补光不过曝。② **V-29**——`SunTimeForStage` 五档表 + `UpdateSunStage`（指数缓动 τ=1.15 s）：开场上午 `elev 0.74/azim 0.72` → 逐段缓降 → **登顶结算黄金时刻 `0.40/1.06`**，色温/天空/雾/阴影方向由既有 `RecomputeSun` 自动跟随，重开回 Intro 自动回清晨。验证：Release **0 warning / 0 error**；`--flow-sim`、`--dump-world --verify-route`（两岛）、`--hero-check`、`--anim-sim` 全 PASS；实机点灯截图确认纸窗暖光 + 灯脚一圈光池（2× 放大衰减平滑、无硬环、灯罩不过曝），黄金时刻同取景 A/B 均值 **R 123→117 / G 142→120 / B 94→60**，整帧 GPU **2.05~2.13 ms**。此前 02:30（**P1.5 主角换 KayKit Knight 完成（H-01~H-09，改动留在工作区）**：离线用 `tools/bake_hero.py` 把 `Knight.glb` 烘成 `assets/hero.sihero`（**15.97 MB / 5227 顶点 / 5432 三角 / 88 帧 / 6 段 @12 fps 逐帧顶点动画**），运行时零骨骼零矩阵数组，只走根 SRV `t3` 的 `StructuredBuffer` 查表；`Props::LoadHero` 全校验 + 缺失时保留程序化兜底；**3 套 Hero PSO**（主通道 / 描边 / 阴影，共用一套根签名与输入布局，`CollectiblePass`/`VegetationPass` 零改动）；`gameplay/HeroAnim` 状态机（按速度选 Idle/Walk/Run + 0.12 s 交叉淡入 + 一次性动作 0.08/0.12 s 混入混出 + Cheer 停末帧 3.2 s）；`PerFrameConstants` **640 → 672 B**（`heroAnim0/1`）。验证：`--hero-check` / `--anim-sim` 双 PASS、Release **0 warning**、固定机位实机截图确认骑士正确出图。**踩坑**：动画标记不能塞进共享 `VSInput`（`CollectiblePass` 复用同一 `VSMain`，会 `E_INVALIDARG` 致命退出），已改为主角独立入口/PSO 并写进 [docs/COLLABORATION.md](StylizedIsland/docs/COLLABORATION.md)。此前 19:22（**P2 主干 V-14 开场运镜 + V-15 登顶结算完成（未提交，改动留在工作区）**：① **开场**——`kFlowIntroSeconds` 改 **3 s**，`GameFlow` 新增 `SkipIntro()` / `IntroProgress()`；`GameSession` 在 `Intro` 阶段冻结玩法，`Input::AnyPressed()` 支持**任意键（含鼠标键/滚轮）跳过**（跳过即补满计时、下一帧推进到 `TO_LANTERN`，后续阶段判定不变）；`Camera` 新增 `SetCinematicOrbit / EndCinematic / FollowPose`，`Renderer` 做**从码头一侧海面上空 3 s smoothstep 推进到角色落位**（落点即当前 Follow 机位，收束不跳镜）+ 前 0.9 s 全屏淡入 + 底部字幕「神社之岛 - 第一关 登岛 / WASD 移动 / E 交互 / Tab 漫游镜头 / 任意键 跳过」（开场期间罗盘/目标行/横幅/`[E]` 提示全部隐藏）。② **结算**——登顶进 `Cleared` 那一刻 **环绕运镜 3.6 s（≈120°）→ 1.1 s 弹金色横幅「第一关通关」+ 结算面板（用时取 `GameFlow::Elapsed()`、收集 `x/8`、石灯 已点亮/未点亮）→ 按 `E` 关闭 → 0.55 s 镜头收束 → 回到可控**；**阶段机不动**，上船后仍由原逻辑进「乘船离岛」。`GameContract.h` 零改动；V-19 重开复位未做。Release 全量重建 0 warning；`--flow-sim --island 1/2`、`--dump-world --island 1 --verify-route` 全 PASS；实机截图 + 日志核对通过（详见 `docs/STATUS.md` 三·十四 / 五·15）。此前（2026-12-28 18:00）：**文档口径统一（只改文档，未动代码逻辑）**：`docs/ROADMAP_V2.md`（进度速览、§一 现状速览整表、P2/P3 完成标记）、`docs/STATUS.md`（Pass 顺序补 `DEBRIS` 共 14 槽并说明收集物沿用计时槽 3、B-12 去掉「前半」旧标注、GPU 区间统一为 2.07~2.34 ms）、`docs/COLLABORATION.md`（slot 表与 Pass 编号补 DEBRIS 顺延）、本文件 §1 状态表按工作区实况校正（新增收集物可视外观 / 击碎岩石碎石粒子 / V-20 三行），并在 `docs/WORKLOG.md` 追加记录。此前（2026-12-28 17:05）：**路线 B B-09 收集物数据与拾取完成（未提交，改动留在工作区）**：两张岛 ini 各新增 `[collect.01] … [collect.08]`（`pos` + 可选 `radius` / `name`），`IslandDesc::collectibles` 解析成列表；`WorldRuntime::TryCollect` 在玩家进入半径时自动拾取并推既有 `EventType::Collected`（`param` = 已收集总数），已拾取点不再触发、不重复计数；`GameSession::Update` 步行且未开图时每帧驱动；`--verify-route` 新增「恰好 8 个 / 全部陆地且不被水淹 / 两两不重叠 / 整链模拟 8/8 且 param 1..8 连续、已拾取不重复计数」校验。Release 全量重建 0 warning；`--dump-world --island 1/2 --verify-route` 双 PASS；`GameContract.h` 零改动（收集进度仍走 `Collected.param`，`NavState` 不加字段）。此前（2026-12-28 14:20）：**✅ 用户实机复测通过（2026-12-28 14:12，反馈「目前你说的我都能验证了」）**：石灯可见可按 `E` 点亮且纸窗暖橙发光、`R` 回石灯旁；鼠标移动直接转镜头（无需右键）、海图 / `Tab` 漫游 / 失焦自动释放光标；地藏等装饰按 `E` 无反应属正常；航行回正等均正常。唯一反馈「鼠标左右转向反了」已修（`a82a638`：`m_followYaw += dx·kFollowYawPerPixel`，鼠标右移 = 镜头右转）。此前（14:10）：**石灯交互修复 + 原神式鼠标自由视角（用户反馈「图中红帽小物不是石灯/石灯无法交互」与「镜头要随鼠标移动转动，类似《原神》」）**：① 石灯——`Props::Place()` 里 7 个装饰石灯（与唯一可交互石灯同款外观、按 `E` 无反应，是「找不到/误认石灯」的根因）全部移除（仍消耗 rng 保持随机序列不变），场上只剩唯一可交互石灯，并把它从水井旁 `(79,-7)` 迁到出生点上坡主路径旁 `(-20,134)`（h=4.65，出生后朝岛心约 15 m 即见 `[E] 点灯`）；`lantern_glow` 重做为六边形发光罩（半径 0.218、y 1.095~1.485、HDR 暖橙 `1.7,1.05,0.40` 过 bloom 阈值），与灯体同落点同缩放、点燃后整扇纸窗透出明显暖橙光；② 镜头——《原神》式第三人称：游玩态窗口**持续捕获光标**（隐藏 + 居中），`Window` 启 **Raw Input**（`RegisterRawInputDevices` + `WM_INPUT`，取 `RAWMOUSE.lLastX/lLastY` 硬件相对增量，过滤绝对坐标设备），`Camera::UpdateFollow` 直接读 `MouseDelta` 转镜头（`kFollowYawPerPixel 0.0032` / `kFollowPitchPerPixel 0.0026`，单帧 ±200 钳制），**无需按右键**、右键拖动不再切换模式；俯仰范围 `[-0.30, 1.35]`（约 -17°~77°），向上看时相机贴地/入水由 `ClampFollowPitchToGround` 逐帧抬回；步行镜头完全由玩家控制不回正，航行时鼠标空闲 2.2 s 后缓慢回正到船尾背后；`Renderer::WantsMouseLook()` + `Window::SetActiveCapture/ApplyMouseCapture` 在海图打开 / `Tab` 漫游 / 失焦 / 非前台时自动释放光标、回来再捕获。**渲染 M0~M5b 完成并实机确认；**玩法 A/B/C 已合入 `main`。**P0 止血（V-01~V-06）已完成并经用户实机复测确认**；**P0.5 漫游镜头（V-38~V-42）与真实模式非漫游导航恢复已实机确认（用户反馈「已正常」）**：`Tab` 开/关漫游镜头（WASD 平移 / Shift 加速 / Q 降 E 升 / 拖拽旋转 / 滚轮推拉 / R 复位；冻结玩法但世界演出继续；隐藏罗盘/提示/箭头/横幅，只显示「漫游镜头」徽标 + 操作行）、`Esc` 三层、`E` 为唯一交互键、`R` 游玩回存档点 / 漫游复位相机、F1 面板显示漫游相机读数。**P1 世界运行时接线（V-07~V-11）代码完成（20:05，Release 0 warning，冒烟与离线校验通过，待用户实机复测）**：`WorldRuntime` 正式接入 `Renderer`/`GameSession`（`LoadIsland(1)` → 以 ini seed 生成地形 → `BuildIslandCpu(&terrain)` 烘焙海图/初始化交互系统）；角色/船地形查询改走 `QuerySurface`；交互物实体化（石灯 `stone_lantern`+发光块、岩石 `rock_block`、石块 `stone_block`，未碎岩石/石灯/石块 XZ 碰撞）；`E` 优先触发最近可交互物（角色自动面向）否则上下船；事件语义理顺（Break/Push 不再发 `Collected`，改 `InteractableChanged` + param 0/1/2）；`NavState` 填全（交互/上下船提示、真实目标、真实海图底图/迷雾/地标、`viewYaw`）；开局「发现新岛」横幅、迷雾揭示与地标发现、`R` 回最近已点亮石灯。**关键修复**：东岸旧码头 (59.6,135.2) 一带沙滩坡度 >38° 整段不可走（角色会卡在出生点），码头/出生点/`boat_01` 地标已迁到西南缓滩 `spawn(-22,149)` / `dock(-22,151.3)`（BFS 连通山顶与 3 个交互物）；`Props::Place()` 不再清空 `hero` 实例；小船实例任何模式都跟随 `BoatPose`，`PlaceAt` 船头朝外海避免起步即搁浅。**第三人称转向修复（2026-12-28 13:40，用户反馈「角色只能朝一个方向前进」）**：原因——`PlayerController` 用角色自身 `yaw` 旋转输入，而 `yaw` 只在 `FaceToward` 交互时改变，所以角色永远朝初始方向、A/D 只是横移。现改为主流第三人称方案：WASD **相对相机**（W 朝屏幕里 / A·D 朝画面左右 / S 朝镜头走回来），角色朝向以 16/s 指数平滑转向移动方向（最短弧：90°≈0.12 s、180°≈0.19 s，被坡度/障碍挡住也会转身面向推动方向）；出生与 `R` 重置后角色面向岛心；Follow 相机步行时**移动中不自动回正**、停步/站立/交互后再回到角色背后（否则相机回正会反馈进相机相对输入，按住 A/D 变成绕圈）。自动化按键注入（`PostMessage`）已验证 D/W/A/S 四向移动、转身、停步回正（此条「停步回正」已被同日 14:10 的原神式自由视角取代：步行不再自动回正、镜头只跟鼠标）。**未做 / 后续**：推石块 0.3 s 缓动与交互音效、存档落盘；P1.5 KayKit Knight 未开工；P2 第一关流程未开工。计划见 [docs/ROADMAP_V2.md](StylizedIsland/docs/ROADMAP_V2.md) 与 [docs/PLAN_HERO.md](StylizedIsland/docs/PLAN_HERO.md)。
>
> **维护要求（后续所有参与者必读）**：每次提交 / 合并——不论代码、着色器、资产、数值、计划还是文档——都**必须**同时更新 **本文件 §1「当前状态」表** 和上面这行「最后更新：日期 + 一句进展」，并在 `docs/STATUS.md`、`docs/WORKLOG.md` 留下对应记录。提 PR 时按 [docs/COLLABORATION.md](StylizedIsland/docs/COLLABORATION.md) §7 的自检清单逐条勾选（其中「已更新 README §1 当前状态与文首最后更新行」为必做项）；**状态没同步的 PR 不合入**。

![M1 地形](StylizedIsland/docs/screenshots/M1_terrain.png)
![M2 海水与云（调优第一轮实机 13:56；云团矩形裁切、海面细碎白条已在后续轮次修正，待新一轮截图替换）](StylizedIsland/docs/screenshots/M2_ocean_clouds.png)
![M3 植被（实机 16:59 默认机位：树 182 / 灌木 162 / 岩石 141 / 草 20,000，DC 21，GPU 1.76 ms；云团/山顶岩色/草簇已按首测调优，沙滩色偏灰的修正见 WORKLOG「M3 首测调优复核」，待下一次截图）](StylizedIsland/docs/screenshots/M3_vegetation.png)
![M3 植被近景（同次实机，俯角 32° 拉到山坡前：树冠/灌木/岩石/草簇与岩顶细节，GPU 1.31 ms）](StylizedIsland/docs/screenshots/M3_vegetation_closeup.png)
![M4.5 道具与风之杖风格海水（实机 18:04 默认机位：山顶鸟居、石灯/石墙/地藏、水井/小祠、长椅、樱花、木拱桥、小帆船；26 实例 13 种网格，TRI 311,398 / DC 86 / GPU 1.78 ms；前景细泡沫格网 + 涌浪色带 + 岸线泡沫环）](StylizedIsland/docs/screenshots/M4.5_props.png)
![M4.5 低角度水面（实机 18:00 俯角 3°：格网按屏幕足迹淡出，只剩前景细线 + 平滑色带 + 干净地平线，无粗白条/撕裂）](StylizedIsland/docs/screenshots/M4.5_water_lowangle.png)
![M5a 后处理首测（实机 18:21 默认机位：RGBA16F HDR 场景 → SSAO → Bloom → ACES；TRI 311,566 / DC 96 / GPU 2.03 ms / FPS 240.6；SSAO 0.12 / BLOOM 0.07 / POST 0.06 ms）](StylizedIsland/docs/screenshots/M5a_post.png)
![M5a 后处理近景（同次实机俯角 15°：树冠/树根/岩石/山坡凹处的 SSAO 柔和暗部与草地高光滚降；GPU 1.73 ms）](StylizedIsland/docs/screenshots/M5a_closeup.png)
![M5a 收尾实机（19:14 默认机位 400 m / 15.5°：远海多尺度涌浪色带 + 稀疏顺风白浪 + 干净海天分界，天空保色；TRI 311,568 / DC 96 / GPU 2.22 ms / FPS 240.6）](StylizedIsland/docs/screenshots/M5a_final_default.png)
![M5a 收尾实机（19:14 近岸视角：岸线白沫带、浅水透青、船身泡沫环）](StylizedIsland/docs/screenshots/M5a_final_shore.png)
![M5a 收尾实机（19:15 俯视 86° 检查角：岛体、岸线与海面）](StylizedIsland/docs/screenshots/M5a_final_topdown.png)
![M5a 远景海面离线预览（默认机位 400 m / 15.5°，按新 `Water.hlsl` 公式与 `PSTonemap` 重放：近/中/远三组方向涌浪色带逐级交棒 + 四层顺风白浪 + 波峰白冠带 + 海雾偏蓝，远海不再是一块平涂浅色）](StylizedIsland/docs/assets/preview_m5a_farwater.png)
![M5b 收尾实机（23:04 默认机位 400 m / 15.5°：HDR → SSAO → Bloom → ACES → TAA，全屏描边只作用于地形 + 道具；TRI 311,662 / DC 98 / GPU 2.42 ms / FPS 240.3）](StylizedIsland/docs/screenshots/M5b_final_default.png)
![M5b 收尾实机（23:05 俯视 86° 检查角：草/树恢复绿色、整岛无黑点，水面干净）](StylizedIsland/docs/screenshots/M5b_final_topdown.png)
![M5b 收尾实机（23:04 山顶草坡近景：细节法线只留很轻的微起伏，无流纹拉丝；地形折痕描边保留）](StylizedIsland/docs/screenshots/M5b_final_grass.png)
![M5b 收尾实机（23:05 鸟居近景：道具几何描边 + 全屏轮廓线，TAA 后细高光稳定）](StylizedIsland/docs/screenshots/M5b_final_torii.png)

> 鸟居近景（岩石水密块面修复后）与低角度水面撕裂修复前的对比见 `docs/WORKLOG.md`「M4.5 复核」。

---

## 1. 当前状态

| 里程碑 / 阶段 | 内容 | 状态 |
|---|---|---|
| M0 | 窗口 / Flip 交换链(×3, AllowTearing) / 清屏 / HUD / GPU 逐 Pass 计时 / 设备丢失重建 | ✅ |
| M1 | 程序化地形（高度场+侵蚀+splat+网格）/ 解析天空 / CSM×3 阴影 / Cel 光照 / 环绕相机 / 太阳调参 | ✅ |
| M2 | 分层海水（深度分层色/白沫/双层法线/菲涅尔/高光/水下焦散）+ 卡通云（穹顶 FBM + 视差云团） | ✅ |
| M3 | 植被（树/灌木/草簇/岩石 程序化低模 + 实例化 + 风场顶点动画 + 双面草光照 + 植被投影） | ✅ |
| M4 | 道具（和风地标：鸟居/石灯/水井/小祠/地藏/长椅/樱花/竹/倒木/木拱桥/芦苇/石墙/栅栏 + 程序化小帆船，共 26 实例 13 种网格）+ 接触阴影 + 克制细描边 + 风摆/船随波 + 道具投影 | ✅ |
| M4.5 | **风之杖 HD 方向融合**：卡通动态海水（Voronoi 泡沫格网 + 深蓝暗环 / Cel 涌浪色带 / 顺风白浪 / 岸线同心泡沫环 / 小船泡沫环）；岩石改为水密 80 面圆润块面；M4 道具整体放大 ~1.5×、木桥提亮；水面花纹屏幕空间抗锯齿 + 掠射角淡出（修低角度撕裂） | ✅ 实机确认（18:04，截图 `M4.5_props.png` / `M4.5_water_lowangle.png`） |
| M5 | 后处理：**M5a** HDR 场景缓冲（RGBA16F）+ SSAO + Bloom 4 级金字塔 + ACES 色调映射 + 开阔海域多尺度涌浪/白浪/海雾补蓝；**M5b** TAA（Halton 抖动投影 + 历史重投影 + 3×3 邻域 clamp）+ 全屏深度/法线描边（Roberts Cross，`O` 开关）+ 地形细节法线（`T` 开关 TAA） | ✅ M5a 实机确认（19:26）；**M5b 实机确认（23:08，四张复测图 `M5b_final_*.png`）** |
| ~~M6~~ | ~~HUD 环境调参面板~~ | ❌ 已取消并回退（2026-12-25）：后续按游戏做、场景固定，不做运行时环境调参（太阳/时段/雾/风/水参数写死）；动态天气后续再议。HUD 只保留相机操作与 O/B/N/T 开关提示 |
| M7 | 性能收口（预算实测、设备丢失演练、文档） | 🚧 代码与文档完成（`docs/PERFORMANCE.md`、HUD `VRAM` 读数、`F9` 与 `--test-device-lost` 演练路径，09:20 实测 TRI 311,589 / DC 98 / GPU 2.60 ms）；**待实机 `F9` 演练与 `PERFORMANCE.md` §8 回填** |
| **路线 A**（M8 / M9 / M11 渲染侧） | 输入与角色/船/相机：`GameSession`、`GameInput`、`PlayerController`、`BoatController`、Follow 相机 + 漫游 Orbit 自由相机（`Tab`）、上下船、船尾迹泡沫（`WakeConstants`）、程序化 Q 版 `hero` 占位（`Props::AppendHeroMesh`）、角色胶囊撞地行走 | ✅ 代码完成并合入 `main`（PR #4，A-01~A-07）；P0/P0.5/P1 已接：默认 Follow 相机、交互键 `E`、叠层读 `GameSession::Nav()`、`mapOpen` 单一状态机、`Tab` 漫游镜头（`C` 已移除）、`WorldRuntime` 注入与 `QuerySurface` 地形查询、交互物碰撞与触发；`Props::Place()` 清空 `hero` 实例 bug 已提前修（H-04） |
| **路线 B**（M10 数据 / M11 多岛管线） | 岛 ini 数据底座（`island_01/02.ini`）、`MapBaker` 海图（512² 底图 + 256² 迷雾）、hero/boat 拆分接口、`StylePack`、`QuerySurface` 与干燥沙滩 spawn、交互物系统（Light/Break/Push + 事件队列）、多岛管线（`island_02` 原型）、`--dump-world --verify-route` 13 项校验 | ✅ 全部交付并合入 `main`（PR #3，B-01~B-08）；**P1 已接入运行时**（`Renderer` 持有 `WorldRuntime`，种子/出生点/码头/海图/交互物/事件全部走 ini 数据） |
| **路线 C**（M12 导航与界面） | `NavOverlay` 罗盘（中文方位字 / `航向 xxx` / 目标菱形 + 距离）、`[E]` 交互提示、事件横幅队列、屏外目标边缘箭头、`M` 实时海图（0.5~3× 缩放 / 拖动平移 / 放钉上限 8 / 右键删钉 / 方向键平移 / 侧栏「收集 n / 8 + 地标 k / m」）、`Audio` 音效占位（XAudio2→winmm→静默）、界面全中文化（`UiText.h` + `BitmapFont` 宋体 12/16/24 px 中文点阵） | ✅ 全部完成 + 收尾 + 实机确认（PR #1，C-01~C-07；11:18 中文游玩态 `C_demo_prompt.png`、11:41 海图 2.66× `C_demo_chart_pins_zoom.png`）；P0 已把叠层切到真实数据源，**P1 V-10 已填全 `NavState`（提示/目标/真实海图/`viewYaw`/事件横幅）**；**待办**：4 张实机截图补拍（见 `DEMO_SCRIPT.md` §4）、音效实机听感未确认 |
| **P0 止血**（合并后） | `ROADMAP_V2.md` V-01~V-06：叠层常驻渲染 + 以 `GameSession::Nav()` 为真实数据源（`--demo-ui` 只当假数据开关）、`mapOpen` 单一状态机（`HandleBack`/`WantsFreeCursor` 同源）、根启动器默认真实模式 + 默认 **Follow** 相机、交互键统一 **`E`**（旧 `F` 改掉；Orbit Q/E 升降移除）、`--island/--style/--demo-nav/--start=boat` 注入 `GameSession`、`MapBaker` warning 清零 + `tools/` 残留清理（旧 `StylizedIsland.bat` 已删，`tools/python` 移出跟踪） | ✅ **已完成（2026-12-27 01:45）并经用户实机复测（18:51，启动器修复后启动正常、本轮功能基本可用）**：Release 编译 0 warning。遗留项已在 P1 处理（`WorldRuntime` 接入 / 真实导航字段填全 / `hero` 实例清空 bug 已修） |
| **P0.5 漫游镜头与键位**（V-38~V-42） | `Tab` **漫游镜头**开关：开启后全部按键变 Orbit 自由相机（WASD 平移 / Shift 加速 / Q 降 E 升 / 拖拽旋转 / 滚轮推拉 / R 复位），关闭回到游玩键位；冻结玩法但世界演出继续；隐藏罗盘/提示/箭头/横幅，只显示「漫游镜头」徽标 + 操作行；F1 面板显示漫游相机读数；`Esc` 三层（海图→漫游→退出）；`C` 切相机与 `toggleCameraPressed` 移除；`R` 游玩回存档点 / 漫游复位相机 | ✅ **已完成（2026-12-27 19:25）**：Release 编译 0 warning；启动冒烟通过；**用户反馈已正常**（Tab 进出 / 无跳镜 / 漫游 R 不复位存档 / Esc 三层 / HUD 无残影） |
| **P1 世界运行时接线**（V-07~V-11） | `WorldRuntime` 进 `Renderer`/`GameSession`（`LoadIsland(1)`、ini seed 生成地形、`BuildIslandCpu(&terrain)` 烘焙海图 + 初始化交互系统）；`PlayerController`/`BoatController` 改走 `QuerySurface`；交互物实体化（石灯+发光块 / `rock_block` / `stone_block`）与 XZ 碰撞；事件语义理顺（Break/Push → `InteractableChanged` param 0/1/2，不再 `Collected`）；`DrainWorldEvents` → 叠层横幅 + 音频；`NavState` 填全（提示 / 目标 / 海图 / `viewYaw` / `showCompass`）；`E` 优先触发最近可交互物（自动面向）否则上下船；Done 后实体变化（石灯亮 / 岩石消失 / 石块移动）；迷雾揭示 + 地标发现；`R` 回最近石灯；码头/出生点从东岸陡滩迁到西南缓滩（`spawn -22,149` / `dock -22,151.3`） | ✅ **代码完成（2026-12-27 20:05）**：Release 0 warning；启动冒烟通过（`P1/V-07 世界就绪`、`交互物实体` 3 个、中文点阵 201 字）；离线 `--dump-world PASS`、`--verify-route PASS`（spawn→dock→summit 陆地覆盖 100%，BFS 从 spawn 可达山顶 + 3 交互物 + 4 地标）；**用户实机复测通过（2026-12-28 14:12）**（石灯点灯 + 发光 + `R` 回石灯、出生/转向/上下船/驾船/海图/漫游均正常；`1_rock_01` 击碎与 `1_block_01` 推石块本轮未单独复测）。已知未做：推石块无 0.3 s 缓动/音效、无落盘存档；**「石灯仅 1 个交互实例而装饰石灯仍在」与「右键环视」已于 2026-12-28 14:10 修复（见下两行）** |
| **P1 修：石灯唯一化 + 发光罩** | 删除 `Props::Place()` 全部 7 个装饰 `stone_lantern`（鸟居 ×2、小祠旁、长椅旁等，与可交互石灯同款外观却按 `E` 无反应）；`island_01.ini` 的 `1_lantern_01` 从 `(79,-7)` 水井旁迁到出生上坡主路径旁 `(-20,134)`；`lantern_glow` 从「小方块+偏移」重做为六边形发光罩（贴合纸窗，半径 0.218 / y 1.095~1.485 / HDR 暖橙），`SetupInteractables` 让发光罩与灯体同落点、`scale 0` 待机 → 点燃后 `1.45` 显形 | ✅ **已完成（2026-12-28 14:10）**：Release 0 warning；离线 `--dump-world/--verify-route PASS`；3 种启动冒烟 PASS（日志「交互物实体 1_lantern_01 @(-20.0, 134.0) h=4.65」）；沙箱内 SendInput/PostMessage + 截图验证：从出生点朝岛心 15 m 见石灯与 `[E] 点灯`，按 `E` 触发 `1_lantern_01 promptKey=LIGHT` 后六扇纸窗变暖橙发光；BFS 出生点可达全部交互物与地标。**用户实机复测通过（2026-12-28 14:12）** |
| **P1 修：原神式鼠标自由视角** | `Window`：Raw Input（`WM_INPUT` → `Input::OnMouseDelta`）+ `SetActiveCapture/ApplyMouseCapture`（游玩态持续捕获：隐藏光标 + 居中；海图 / `Tab` 漫游 / 失焦 / 非前台自动释放）；`Camera::UpdateFollow` 重写：鼠标增量直接转 yaw/pitch（无需右键、步行不回正）、俯仰 `[-0.30,1.35]`、`ClampFollowPitchToGround` 抬头贴地/入水自动抬回、航行鼠标停 2.2 s 回正船尾、滚轮只改 `m_followDistance`；`Renderer::WantsMouseLook()` 闸门；`main.cpp` 每帧 `SetActiveCapture` | ✅ **已完成（2026-12-28 14:10）**：Release 0 warning；3 种启动冒烟 PASS（日志「Raw Input 鼠标已启用」）；临时探针 + `SendInput` 鼠标注入实测：右移 120 px → camYaw 2.993→2.609、下移 60 px → pitch 0.270→0.526、左移 60 px 回移、`W/D` 沿 viewYaw 移动且相机不自动回正，探针已清除。水平转向反向已按用户反馈取反（`a82a638`：右移 camYaw 增大 = 镜头右转），HUD 提示行同步为「鼠标 视角」。**用户实机确认（2026-12-28 14:12，除水平转向已修外其余各项正常）** |
| **P1.5 主角模型与动画** | KayKit Knight（CC0，原版完整装备外观已拍板）离线烘焙为 `assets/hero.sihero` 逐帧顶点动画（Idle/Walking/Running/Interact/1H_Chop/Cheer，12 fps，88 帧，1.60 m），`HeroAnim` 状态机 + 主通道/描边/阴影三 pass 同源姿态 | ✅ **已完成（2026-12-29 02:30，H-01~H-09，改动留工作区）**：`tools/bake_hero.py`（纯标准库）烘出 **15.97 MB / 5227 顶点 / 5432 三角 / 88 帧 / 6 段**，运行时只走根 SRV `t3` 查表；`Props::LoadHero` + 3 套 Hero PSO + `PerFrameConstants` 640→672 B；`--hero-check` / `--anim-sim` 双 PASS、Release 0 warning、`--bench --bench-view=0` 实机骑士正确出图；**用户实机复测通过（02:40：待机/走/跑/交互全部正常）**，详见 [docs/STATUS.md](StylizedIsland/docs/STATUS.md) 三·二十一 |
| **路线 B B-09 收集物** | 岛 ini `[collect.01..08]`（两岛各 8 点：`pos` / `radius` / 显示名）；`IslandDesc::collectibles`；`WorldRuntime::TryCollect` 进半径自动拾取 → 既有 `EventType::Collected`（`param` = 已收集总数，已拾取点不再触发）；`--verify-route` 扩「8 个 / 陆地不淹 / 不重叠 / 整链模拟 8/8 且计数连续」 | ✅ **已完成（2026-12-28 17:05，未提交）**：Release 全量重建 0 warning；`--dump-world --island 1/2 --verify-route` 双 PASS（两岛 8 点全部 `walkable=1`、整链 8/8、param 1..8 连续）；~~无可视小物件~~ **→ 已由同日 17:20 的收集物可视外观补齐（见下一行）**；进度只在内存、`GameContract.h` 零改动 |
| **收集物可视外观**（B-09 收尾） | 8 件程序化低模（海玻璃 / 贝壳 / 漂流木 / 铃铛 / 御守 / 小神像 / 旧铜钱 / 海图碎片，共 525 三角）落在 8 个收集点上，复用 `Prop.hlsl` 的 Ramp 着色 + inverted-hull 墨线（无新 HLSL、无外部模型）；悬浮 0.95 m + 缓慢自转，拾取瞬间 0.22 s 缩没 + 复用碎屑池放 12 颗 HDR 暖金闪屑 | ✅ **已完成（2026-12-28 17:20，未提交）**：`CollectiblePass` 与道具同用计时槽 3「PROP」（不新增 Pass、不重排 HUD）；Release 全量重建 0 warning；`--dump-world --island 1/2 --verify-route` 双 PASS；实机整帧 GPU **2.07~2.34 ms**（改前 2.10 ms） |
| **击碎岩石碎石粒子** | 岩石击碎瞬间播放 44 块低模碎石（八面体、轴角自转、地面反弹、末尾缩没）+ 9 团尘土（相机朝向软圆 billboard）；颜色走既有 Ramp（碎块 = `rock_block` 基色、尘土 = Ramp 行 4 浅色端）；数量/初速/寿命/重力为 `DebrisPass::Params` 常量，岛 ini 可加 `[fx.debris]` 覆盖 | ✅ **已完成（2026-12-28 16:45，未提交）**：新增 `passes/DebrisPass` + `shaders/Debris.hlsl`，插在道具与全屏描边之间（新 Pass 4「DEBRIS」，OUTLINE~HUD 顺延 5~13）；岩石原有隐藏逻辑零改动，无粒子时不提交 Draw；用户实机击碎验证，整帧 GPU 2.10 ms |
| **P3 V-20 Poisson Disk 软阴影** | `SampleShadow` 由固定 3×3 PCF 改为「中心 0/1 判定 + 8 个八边形半影探针 → 仅半影区展开 16 点 Poisson Disk + 每像素旋转」；核半径按级联递增（近 1.0 / 远 2.5 texel） | ✅ **已完成（2026-12-28 16:00，未提交）**：实测整帧 GPU 2.28 ms（旧 2.29 ms）；半影外每像素仍 9 次比较；后续 V-21 / V-23 / V-24 / V-25 / V-27 已陆续完成（见下行） |
| **P2~P5 第一关流程 + 画面** | 第一关五步主线（开场运镜→点亮石灯[存档]→击碎堵路岩石→推石块入槽→登顶结算）+ 8 收集物 + `GameFlow` 状态机 + `--flow-sim`；赛璐璐阴影（Poisson Disk 软阴影 / 半影 / 级联混合 / 三级阴影色阶 / 阴影色相与暖色交界线 / 水面接收阴影 / bias）、石灯点光与太阳时段、接触阴影与描边距离衰减、打磨 | 🚧 **部分完成**：**P2 主干已完成**——收集物一支（B-09 数据与拾取 + 收集物可视外观）、`GameFlow` 七阶段状态机与 `--flow-sim`（V-12）、顶部目标引导行（V-13）、开场 3 s 运镜 + 淡入 + 字幕 + 任意键跳过（V-14）、登顶环绕运镜 + 金色横幅 + 用时/收集结算面板（V-15）、落水/越界回存档点（V-17）、重开与状态复位（V-19）；**P3 已完成 V-20 软阴影 / V-21 级联混合 / V-23 + V-24 三级色阶与阴影色相 / V-25 水面接收阴影 / V-27 bias 调优 / V-22 PCSS 真半影**，剩 V-26（云影，可选）；**P4 已全部收口（V-28/V-29/V-31/V-32，V-30 god rays 可选未做）**；**P2 已全部收口（V-18 数据收口 2026-12-29 17:15：2 m 网格可达性 + 岩石挪到隘口 `(-27,105)` + 推块跟随 + 上船点断言）**；**2026-12-30 第一关关卡地图重整**：推石块挪到西脊拐弯 `(-25,14)`（槽位 `(-22.2,8.6)`）、8 个收集点重排为「主线五连 + 水井/木桥两条支线 + 鸟居前收尾」（见 [docs/STATUS.md](StylizedIsland/docs/STATUS.md) 三·三十一）；**P5 已完成 V-33 音效可听辨（44.1 kHz / 13 套事件音色 / 双声部防爆音 / `--audio-check` 13 项 OK）、V-34 HUD 键位文案（含音效后端行、F9 标注、标题去 M5）、V-35 文档统一、V-36 演示材料（8 张截图 + 3 分钟分镜，推块/结算 2 张待真人补拍）**，**V-37 质量门已过并提交 `0eb235d`**；可选多岛加载未做；V-26（云影）/ V-30（god rays）已评估并回退；`save.ini` 落盘存档与 720p/4:3 复测已完成（见顶部「当前阶段」）；P1.5 主角已完成（见上表）（[docs/ROADMAP_V2.md](StylizedIsland/docs/ROADMAP_V2.md)） |
| M8~M13 原里程碑 | 已重组为上面三条路线（A/B/C）与 ROADMAP_V2 的 P0~P5；对应关系见 `WORKSTREAMS.md` 与 `NEXT_PLAN.md` §七 | ✅ 路线均已合入；体验向目标（第一关/画面）仍在后续阶段 |

技术方案见 [docs/PLAN.md](StylizedIsland/docs/PLAN.md)，逐轮实现记录与踩坑见 [docs/WORKLOG.md](StylizedIsland/docs/WORKLOG.md)，
**当前进展与对接**见 [docs/STATUS.md](StylizedIsland/docs/STATUS.md) 与 **[docs/ROADMAP_V2.md](StylizedIsland/docs/ROADMAP_V2.md)**（含合并后问题清单 [docs/NEXT_PLAN.md](StylizedIsland/docs/NEXT_PLAN.md)、主角详案 [docs/PLAN_HERO.md](StylizedIsland/docs/PLAN_HERO.md)），
**三条路线分工与接口契约见 [docs/WORKSTREAMS.md](StylizedIsland/docs/WORKSTREAMS.md)**，**接手/协作规范见 [docs/COLLABORATION.md](StylizedIsland/docs/COLLABORATION.md)**。

## 2. 环境要求

| 项 | 版本 |
|---|---|
| Windows | 10 2004+ / 11（需要 DXGI 1.6 Flip、Feature Level 12_2） |
| Visual Studio | 2022（MSVC v143，C++20） |
| Windows SDK | 10.0.26100（自带 `dxcompiler.dll` / `dxil.dll` / `dxcapi.h`） |
| GPU | 支持 D3D12 FL 12_2（实测 RTX 4060 Laptop 最高 SM 6.6、RTX 3060 Laptop 最高 SM 6.5；DXC 目标 profile 按设备实际 SM 自动取 `6_0`~`6_6`，不会硬编码 `6_6`） |
| CMake | 可选（没有 cmake 时走 MSBuild 通道） |

## 3. 编译与运行

```powershell
# 一键（编译 Release + 启动）：直接双击仓库根目录的 一键启动StylizedIsland.bat
#   默认进入真实玩法：Follow 跟拍相机 + WASD 移动 / Shift 冲刺 / 鼠标移动 视角 / 滚轮 推拉 / E 交互 / R 回存档点 / TAB 漫游镜头 / M 海图
#   导航叠层常驻渲染（真实数据：罗盘 / [E] 提示 / 横幅 / 海图全部来自 WorldRuntime）；其他开关原样转发（如 --start=boat / --island=2 / --test-device-lost）
# 假数据演示（路线 C 罗盘 / 提示 / 横幅 / 海图假位姿）：一键启动StylizedIsland.bat /demo（带 --demo-ui）
# 只编译不启动：一键启动StylizedIsland.bat /buildonly；查看全部选项：/help

# 其他启动开关（路线 A/B 已合入 main，P0 已注入 GameSession）：
#   --demo-nav          用假位姿点驱动 Follow 相机（C 键切相机已移除；漫游仍用 TAB）
#   --start=boat        开局在船上（Sailing 模式）
#   --island=N / --style=N  选岛与风格包（已注入；当前地形/风格仍固定首岛默认，多岛加载待 P1）
#   --dump-world --island N --verify-route   离线校验通道（不建 GPU：关卡数据 + 2 m 网格可达性 + 岩石堵路 + 上船点）
#   --flow-sim --island N                    离线跑第一关七阶段全链（含「通关 → 重开 → 再通关」）
#   --hero-check / --anim-sim                主角资产格式与动画状态机自检（不建窗口）
#   --audio-check                            音色自检（13 种：时长/峰值/首尾样本/削波/直流）
#   --test-device-lost  启动后自动重建 GPU 资源 3 次（M7 设备丢失演练）

# 或者在 StylizedIsland/ 目录内单独操作：
# 一键编译（Debug），自动把 dxcompiler.dll / dxil.dll 拷到 bin\，并同步 shaders\
powershell -ExecutionPolicy Bypass -File .\build.ps1

# 编译并直接启动
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Run

# Release
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Configuration Release
```

> **启动入口现状（P0 已完成）**：根目录 `一键启动StylizedIsland.bat` **默认真实玩法**（不带 `--demo-ui`；`/demo` 才带假数据演示，`/plain` 为保留别名）；`StylizedIsland/StylizedIsland.bat` 已删除。真实模式默认 Follow 相机；导航叠层始终 Build/Render，数据直接读 `GameSession::Nav()`（当前仅有位姿/onBoat/mapOpen，罗盘提示目标与海图数据要等 P1 接 `WorldRuntime` 后才显示）。`--demo-ui` 仅作假数据源开关（假位姿/假事件/叠层自管 M）。**运行时镜像**：脚本把 `StylizedIsland\bin` 同步到 `%LOCALAPPDATA%\StylizedIsland\run` 并从那里启动（本项目目录下的 exe 在部分沙箱/策略会话里会被拒绝启动，表现为 `exit 5` 且无窗口无日志），退出后把 `island.log` 拷回 `StylizedIsland\island.log`；修改 `bin\shaders` 或 `bin\assets` 下次启动会自动同步。

CMake（已安装 cmake 的环境）：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

产物 `bin\StylizedIsland.exe`，运行日志 `island.log` 写在进程启动目录（用一键启动脚本时在 `StylizedIsland\island.log`，直接双击 bin 里的 exe 时在 `bin\island.log`；共享模式打开，运行中也能读）。
着色器是**运行时编译**：从 exe 同级的 `shaders\` 读取 `.hlsl`，改完着色器重启即可，不必重新编译 C++。

> 若一键启动脚本停在 `[1/2] Building StylizedIsland (Release)...` 不动，且窗口标题开头出现「选择 / Select」字样：这是 cmd 的快速编辑（QuickEdit）模式被鼠标点击选中文本后**暂停了控制台输出**，不是编译卡死。按一下 `Esc`（或右键）即可继续。`build.ps1` 现在会在启动时关闭本窗口的 QuickEdit，`一键启动StylizedIsland.bat` 也会把标题改为 `StylizedIsland Launcher`，避免误触。

## 4. 操作

| 键 | 功能（**真实玩法，默认启动**） |
|---|---|
| `W A S D` | 角色移动 / 驾船（`W/S` 油门、`A/D` 舵）；`Shift` 冲刺（海图打开时冻结操控） |
| 鼠标移动 / 滚轮 | **原神式视角**：游玩态光标常驻捕获，移动鼠标直接转镜头（无需按键；俯仰 −17°~77°，抬头贴地自动抬回）/ 滚轮推拉（步行约 6 m、航行约 15 m；步行不回正，航行鼠标停 2.2 s 回船尾；开海图 / `Tab` 漫游 / 失焦时释放光标） |
| `E` | **交互**：上船 / 下船（距船 ≤2.6 m 上船；靠岸慢速下船）+ 点灯（存档）/ 击碎岩石 / 推动石块（提示 `[E] 上船·下船·点灯·击碎·推动`） |
| `R` | 游玩态：回最近点亮的石灯（角色/船/模式重置，相机复位到角色身后）；**通关后**：整关重开（同时删除 `save.ini`）；**漫游态**：相机复位到进入漫游时的机位（不触发存档重置） |
| 存档 | 进度自动落盘到**工作目录 `save.ini`**（与 `island.log` 同层，启动器退出时一起拷回 `bin\`）：点灯/击碎/推块/收集变化后 0.8 s 内写盘；下次启动自动读档并站回石灯旁。删掉该文件即从头开始 |
| `M` | 开 / 关实时海图（`GameSession` 单一状态机：冻结操控 + 自由光标；图内滚轮缩放、左键放钉/拖动、右键删钉、方向键平移；底图 / 等高线 / 迷雾 / 地标 / 图钉均为真实数据；漫游态忽略） |
| **`Tab`** | **进入 / 退出漫游镜头**（Orbit 自由相机；漫游态键位见下表；海图打开 / 上下船过渡中忽略） |
| `O` | 开 / 关描边（几何描边壳 + 全屏深度/法线描边；HUD `PROP` 行 `OUTLINE ON/OFF` 同步） |
| `B` / `N` / `T` | 开 / 关 Bloom / SSAO / TAA（HUD `POST` 行同步；用于 A/B 对比，链路照常跑） |
| `F1` / `V` | 显隐调试面板（真实模式默认展开；`--demo-ui` 下默认收起、罗盘贴顶居中） / 垂直同步 |
| `F9` | **设备丢失恢复演练**：先等 GPU 完成，再走与真实设备丢失相同的完整重建路径（F1 面板按键行已标注；细节见 `docs/PERFORMANCE.md` §6） |
| `Esc` | 三层：先关海图（若开）→ 再退漫游镜头（若在漫游）→ 最后退出游戏 |

**漫游镜头键位（`Tab` 开启后全部按键归相机）**

| 键 | 功能 |
|---|---|
| `W A S D` / `Shift` | 平移 / 加速（速度随视距缩放） |
| `Q` / `E` | 降 / 升（支点沿 Y 轴升降；此状态下 `E` 不再交互） |
| 左键拖动 / 右键按住 | 旋转视角 |
| 滚轮 | 推拉（3~1400 m） |
| `R` | 相机复位到进入漫游时的机位 |
| `Tab` / `Esc` | 返回游玩（Follow 相机原位恢复；位置 / 朝向 / 存档点 / 进度不变） |

> 漫游态下 `M` / `E` 交互 / `Shift` 冲刺等游玩键位全部不生效（先退出漫游）；`F1 / V / O / B / N / T / F9` 全局开关两种状态都有效。漫游时冻结玩法（角色 / 船 / 计时 / 交互）但世界演出继续（水波 / 风摆 / 云 / 小船随波）；HUD 隐藏罗盘 / 提示 / 目标箭头 / 事件横幅，只显示顶部「漫游镜头」徽标 + 操作行，F1 面板显示漫游相机位置 / 偏航 / 俯仰 / 距离。`--demo-ui` 演示层不参与漫游，但 `/demo` 下 `Tab` 仍可用于自由看岛。`C` 切相机已移除（相机只有「游玩 Follow」与「漫游 Orbit」两态）。

> `--demo-ui`（`/demo`）假数据演示：额外用假位姿/假事件驱动罗盘、`[E]` 提示、事件横幅与海图（M 由叠层自己管）。默认入口已不再带 `--demo-ui`。

> 原来的 `1/2/3` 晨/午/黄昏与方向键调太阳随 M6 一并取消：场景固定为默认太阳（仰角 ≈42°、方位 41°）。TAA 的 Halton 亚像素相位现在只在相机移动时推进、静止时冻结，所以静止画面不再有 ±0.5 px 的轻微晃动。

## 5. 目录结构

```
StylizedIsland/
├─ CMakeLists.txt / StylizedIsland.vcxproj   # 两套构建入口（改了源文件记得两边都加）
├─ build.ps1 / run.ps1                       # 本机编译验证与启动
├─ assets/
│  ├─ props.siprop                           # M4 道具烘焙产物（SIPROP1，24 件网格 / 13,800 三角 / 1.4 MB）
│  ├─ islands/island_01.ini, island_02.ini   # 路线 B：岛数据底座（地形参数 / 地标 / 交互物 / 收集物 / 关卡规则）
│  └─ licenses/                              # SakuraRally MIT 许可与 README（再分发必须保留）
├─ tools/
│  └─ bake_props.py                          # 离线烘焙器：资源/场景素材/*.glb → props.siprop（含程序化小帆船）
│                                            # （bmp2png.py：BMP→PNG 对照；合并残留已在 P0 清理；tools/python 为本地嵌入环境不入库）
├─ docs/
│  ├─ STATUS.md                              # 交接速览（做到哪 / 怎么跑 / 未完成 / 已知问题）
│  ├─ ROADMAP_V2.md                          # 2026-12-27 起的计划：P0 止血 → 第一关可玩化 → 赛璐璐阴影 → 打磨
│  ├─ NEXT_PLAN.md                           # 合并后检查结论（P0/P1/P2 问题清单）
│  ├─ PLAN_HERO.md                           # 阶段 P1.5 主角模型/动画接入详案（KayKit Knight，已落地）
│  ├─ PLAN.md                                # 技术方案与验收锚点
│  ├─ WORKLOG.md                             # 逐里程碑工作记录 + 踩坑
│  ├─ COLLABORATION.md                       # 协作指南（怎么加 Pass / 规范 / 提交自检清单）
│  ├─ PERFORMANCE.md                         # M7 性能预算：目标 vs 实测 / Pass 耗时 / 显存拆解 / 设备丢失演练
│  ├─ WORKSTREAMS.md                         # M8+ 三条并行路线（A/B/C）、接口契约、CP 检查点、GitHub 协作规范
│  ├─ DEMO_SCRIPT.md                         # 10~15 分钟演示流程 + 截图归档清单
│  ├─ ASSETS.md                              # 素材调研结论、烘焙清单、授权
│  ├─ assets/                                # 素材预览图（preview_*.png）
│  └─ screenshots/                           # 里程碑截图 + `C_demo_*.png`（路线 C 中文界面实机）
├─ shaders/
│  ├─ Hud.hlsl  Sky.hlsl  Terrain.hlsl  Vegetation.hlsl  Prop.hlsl  Water.hlsl
│  ├─ CloudBillboard.hlsl  ShadowDepth.hlsl
│  └─ common/
│     ├─ Common.hlsl                         # 数学工具 / 屏幕射线
│     ├─ Noise.hlsl                          # 值噪声 / fBm / 抖动
│     ├─ StylizedLighting.hlsl               # Cel 色阶 + 高光块 + Rim + CSM + 雾
│     └─ SharedTypes.h                       # 每帧常量（C++ 镜像：src/render/FrameConstants.h）
└─ src/
   ├─ main.cpp                               # 主循环、启动开关解析、热键、设备丢失恢复
   ├─ core/                                  # Window Input Timer Log Device CommandQueue SwapChain
   │                                         # DescriptorHeap FrameResources(UploadArena) Uploader
   │                                         # RootSignatureBuilder PsoCache ShaderCompiler
   ├─ render/                                # Renderer（Pass 编排）GpuProfiler FrameConstants
   ├─ gameplay/                              # 路线 A：GameSession（输入→玩家/船/相机总控）GameInput
   │                                         # PlayerController BoatController GameContract（契约结构）
   ├─ world/                                 # 路线 B：WorldRuntime MapBaker Interactable StylePack
   │                                         # IslandDesc IniDoc（读 assets/islands/*.ini）
   ├─ audio/                                 # 路线 C：Audio（XAudio2 → winmm → 静默，代码合成占位音效）
   ├─ scene/                                 # Camera  Terrain  Vegetation（树木/灌木/草/岩网格与散布）
   │                                         # Props（读 siprop + 按地形规则摆放 + 接触阴影网格 + 程序化 hero 占位）
   ├─ shading/                               # RampBaker（256×8 Cel/材质渐变 LUT）
   ├─ passes/                                # ShadowPass(CSM×3，含植被/道具投影)  SkyPass  TerrainPass
   │                                         # VegetationPass(实例化植被)  PropPass(道具主体/描边/接触阴影/投影)
   │                                         # WaterPass(全屏解析海面)  CloudPass(视差云团)
   └─ ui/                                    # BitmapFont（内嵌 ASCII 字模 + 中文点阵） Hud  NavOverlay  UiText（中文文案）
```

## 6. 当前实测预算（Release 1920×1055，RTX 3060 Laptop，VSync 开）

| 指标 | M2 实测（基线） | M3 实测（16:50 首测） | M4 / M4.5 预期（待实机确认） | 目标 |
|---|---|---|---|---|
| 三角 | 74,420（地形 73,730 + 云团 30 + HUD） | **279,440**（地形 73,730 + 植被 204,904 + 云团 14 + HUD） | **311,268**（地形 73,730 + 植被 204,904 + 道具 11,924 + 描边 11,284 + 接触阴影 160 + 云团 14 + HUD 792；岩石由 20 面改 80 面后植被 +8,460） | < 600k |
| DrawCall | 8（阴影 3 / 天空 1 / 地形 1 / 水面 1 / 云团 1 / HUD 1） | **21**（阴影 12 = 地形 3 + 植被 9 / 天空 1 / 地形 1 / 植被 4 / 水面 1 / 云团 1 / HUD 1） | **87**（阴影 51 = 地形 3 + 植被 9 + 道具 13×3 / 天空 1 / 地形 1 / 植被 4 / 道具接触 1 + 主体 13 + 描边 13 / 水面 1 / 云团 1 / HUD 1） | < 150 |
| GPU 整帧 | **1.59 ms**（Shadow 0.25 / Sky 0.05 / Terrain 0.75 / Water 0.54 / Cloud 0.00 / HUD 0.01） | **1.76 ms**（Shadow 0.32 / Sky 0.10 / Terrain 0.65 / VEG 0.18 / Water 0.46 / Cloud 0.04 / HUD 0.01）；近景 1.31 ms | 待实测（新增 `PROP` 槽；WATER 增加 Voronoi 格网 + 长波色带，预计整帧 < 2.3 ms） | 1080p 60fps |
| CPU 提交 | 4.17 ms，实测 FPS 248 | **3.99 ms，实测 FPS 240.1** | 待实测（多 26 次实例化提交，预计 < 4.3 ms） | — |
| 显存 | ≈ 55 MB（地形 VB/IB + splat + CSM + LUT + 主深度 SRV 复用原深度资源） | ≈ 57 MB（植被静态网格 < 0.1 MB + 实例缓冲 ≈ 1.0 MB：树/灌/岩 ≈ 220 实例 + 草 20,000 簇） | ≈ 59 MB（+ `props.siprop` 1.4 MB 顶点/索引 + 实例/接触阴影缓冲 < 0.1 MB） | < 1.5 GB |
| 地形 + 植被 CPU 生成 | 地形 ≈ 500 ms | 植被散布另加 ≈ 数十 ms（仅启动一次，日志打印实际值） | 道具读文件 + 摆放另加 ≈ 数十 ms（启动日志打印件数/实例/三角） | 启动可接受 |

> M4/M4.5 的三角与 DC 为独立控制台验证程序（`Props` CPU 摆放）与 HUD 计数公式的推算值。**M4.5 实机确认（18:04 默认机位 / 18:00 俯角 3°，用户截图已归档）**：TRI **311,398** / DC **86** / GPU **1.42~1.78 ms**（Shadow 0.24~0.30 / Sky 0.10~0.15 / Terrain 0.29~0.40 / VEG 0.16~0.17 / PROP 0.01 / Water 0.51~0.56 / Cloud 0.04 / HUD 0.01）/ CPU 3.84~3.86 ms / FPS **236.8~236.9**；低角度水面无粗白条与撕裂，岩石/道具比例已确认。M4 首测（17:35）实测：GPU 1.23~1.76 ms、FPS 239~244、TRI 302,942、DC 86。
>
> **M5b 实机确认（23:08）与 M7 收口（2026-12-25 09:20，默认机位，VSync ON 144 Hz 内屏）**：TRI **311,589**（地形 73,730 / 植被 213,364 / 道具 11,924）/ DC **98** / GPU **2.60 ms**（SHADOW 0.29 / SKY 0.10 / TERRAIN 0.58 / PROP 0.00 / OUTLINE 0.03 / VEG 0.19 / WATER 0.69 / CLOUD 0.04 / TAA 0.10 / SSAO 0.11 / BLOOM 0.07 / POST 0.06 / HUD 0.01）/ CPU **6.78 ms** / FPS **142.1**。HUD 的 `GPU` 行新增 **`VRAM … MB`**（DXGI `QueryVideoMemoryInfo` 本地段进程用量，每 0.5 s 刷新）；完整预算表、显存拆解、`F9` / `--test-device-lost` 设备丢失演练步骤与复测记录见 **[docs/PERFORMANCE.md](StylizedIsland/docs/PERFORMANCE.md)**。

> **P5 基线（2026-12-29 17:20，`--bench --bench-view=0 --bench-frames=240 --bench-warmup=60`）**：整帧 GPU **1.938 ms**（SHADOW 0.151 / SKY 0.044 / TERRAIN 0.600 / PROP 0.045 / DEBRIS 0.000 / OUTLINE 0.245 / VEG 0.006 / WATER 0.443 / CLOUD 0.006 / TAA 0.093 / SSAO 0.178 / BLOOM 0.067 / POST 0.055 / HUD 0.003），预算 16.7 ms（余量 ~8.6×）；P3/P4/P5 全部改动（软阴影 / 色阶 / 点光 / 接触阴影 / 描边衰减 / 音效 / HUD）都在这条基线上，未超预算。分项数据见 [docs/PERFORMANCE.md](StylizedIsland/docs/PERFORMANCE.md) §9~§12。

> **M5a 实机首测（18:21，两张用户截图：默认机位 / 俯角 15° 近景，已归档）**：TRI **311,566 / 311,568** / DC **96** / GPU **2.03 ms（远）/ 1.73 ms（近）**（Shadow 0.30~0.33 / Sky 0.10 / Terrain 0.59~0.70 / VEG 0.16~0.20 / PROP 0.01~0.02 / Water 0.10~0.56 / Cloud 0.02~0.04 / **SSAO 0.12 / BLOOM 0.07 / POST 0.06** / HUD 0.01）/ CPU 3.73~3.85 ms / FPS **240.6 / 239.1**。SSAO 暗部干净无噪点，Bloom/ACES 后高光裁切从 8.2% 降到 2.9%；**发现 ACES + Bloom 把青蓝天空洗淡**（纯蓝天饱和度 0.36 → 0.28，近景 0.48 → 0.28），已修：Bloom 阈值改按亮度判定（0.82 / 膝宽 0.14，强度 0.32→0.38）+ 色调映射按亮度对高光回补饱和度（`1.06 + 0.70·smoothstep(0.58,0.94,l)`），离线重放纯蓝天饱和度回到约 0.31、云/岛/水对比提升（`docs/assets/preview_m5a_sky.png`），待下一次实机复测。

## 7. 已知限制

- **本轮新增限制（2026-12-29 17:20）**：① 存档为**单槽**，无界面删除/多槽位，删文件即重置；写入是「进度变化 + 0.8 s 节流」，进程被强杀可能丢最后不到 1 s 的进度；读档回到石灯或出生点（不保存任意位置），不保存海图迷雾与镜头朝向；② 分辨率只实测了 **1280×720** 与 **1024×768**，**1440p 因本机 1080p 显示器无法取图**（同一套 `s = min(w,h)/1080` 缩放入口）；4:3 下目标行与罗盘略挤，16:9 正常；③ 本机 `keybd_event` / `PostMessage` 注入不进游戏窗口（原因未定位），演示截图改用 `--no-hud` 开关而非按 F1。
- **P1 世界运行时接线已完成（2026-12-27 20:05，V-07~V-11；Release 编译 0 warning；启动冒烟 + 离线 `--dump-world PASS` / `--verify-route PASS` 通过）＋ 用户实机复测通过（2026-12-28 14:12）**：
  - 已落地：`Renderer` 持有 `WorldRuntime`（`LoadIsland(1)` → 以 ini `seed=20261224` 生成地形 → `BuildIslandCpu(&m_terrain)` 烘焙海图并初始化 3 个交互物）；`GameSession` 注入世界指针，出生点/码头取 `island_01.ini` 的 `spawn/dock`；角色/船地形查询走 `QuerySurface`（保留无世界时的旧逻辑兜底）；交互物实体化（石灯 `stone_lantern` + 发光块 `lantern_glow`、岩石 `rock_block`、石块 `stone_block`，按状态切换实例/位置）；未碎岩石 / 石灯 / 石块 XZ 碰撞；`E` 优先触发最近可交互物（角色自动面向），否则上下船；`Interactable::Trigger` 中 Break/Push 改发 `InteractableChanged`（`param` 0=石灯 / 1=岩石 / 2=石块），`Collected` 只留给真实收集物；`DrainWorldEvents` → 叠层横幅 + 音频占位；`NavState` 填全（提示优先级 交互物 > 上船 > 下船、目标步行→最近可用交互物/航行→岛心、`map` 真实底图/迷雾/地标、`viewYaw`、`showCompass`）；迷雾揭示（首帧/移动 ≥2 m 半径 42 m）+ 地标发现；开局「发现新岛」事件；`R` 回最近已点亮石灯旁（否则出生点）。
  - **码头/出生点迁移**：旧东岸 `(59.6,135.2)` 一带沙滩坡度 > 38° 整段不可走（`QuerySurface::walkable=0`），角色出生后会原地卡住；已把 `dock` 改到 `(-22.0, 151.3)`（depth 1.08 m）、`spawn` 改到 `(-22.0, 149.0)`（h 0.81、walkable，朝岛心 2 m/5 m 均可走）、`boat_01` 地标同步迁移。`--verify-route` 两段路线陆地覆盖率 100%，离线 BFS（0.5 m 网格 walkable 四邻域）从 spawn 可达山顶、3 个交互物与 4 个地标。小船实例现在任何模式都跟随 `BoatPose`；`PlaceAt` 使船头朝外海，出生/重置后按 `W` 直接驶向深水（dock 余量仅 0.18 m，朝岛心会立即搁浅）。
  - 已知取舍/未做：推石块无 0.3 s 缓动与音效（瞬时沿岛心方向推进 1.6 m）；`ResetToSavePoint` 的 `m_saveX/Z` 未与 `InteractableSystem` 存档点双向同步；~~石灯只在 `(79,-7)` 放 1 个交互实例（原装饰石灯仍在）~~ → **已于 2026-12-28 14:10 修复：装饰石灯全部移除、唯一可交互石灯迁到出生上坡主路径旁 `(-20,134)`、`lantern_glow` 改六边形发光罩（见 `STATUS.md` 五-1k）**；`hero` 程序化占位仍无动画（P1.5）；`nav.map` 地标 `kind` 由 C 侧映射，海图图钉点击与收集物（`Collected`）仍待 P2。
  - 实机确认（2026-12-28 14:12，用户反馈「目前你说的我都能验证了」）：出生点朝岛心可见石灯与 `[E] 点灯`、按 `E` 点亮后纸窗暖橙发光、`R` 回石灯旁；地藏等装饰按 `E` 无反应属正常；鼠标移动直接转镜头（原神式，水平转向反向已在 `a82a638` 修正）；`M` / `Tab` / 失焦光标释放、回到游戏重新捕获；`--start=boat` 航行与回正正常。**本轮未单独复测**：`1_rock_01` 击碎岩石、`1_block_01` 推石块到槽位、发现横幅/音效听感、`--island 2`。
- **P0 / P0.5 已完成并经用户实机确认**（P0 止血 V-01~V-06；P0.5 漫游镜头 V-38~V-42 与真实模式导航恢复）：`Tab` 进出 Orbit 自由相机（冻结玩法 / 世界演出继续 / 隐藏罗盘提示箭头横幅 / 徽标 + 操作行 / F1 读数）、`C` 与 `toggleCameraPressed` 已移除、`R` 在漫游中复位相机、`Esc` 三层；隐藏罗盘/提示/箭头/横幅由 `NavOverlay` 按 `roam` 处理。已知取舍：漫游键位由 `Camera::UpdateOrbit` 直接读原始输入，退出漫游为瞬时原位恢复（0.2~0.25 s 平滑回位未做）；海图打开 / 上下船过渡中忽略 `Tab`（后续开场 / 结算运镜并入 `CanToggleRoam()`）。
  - `--island / --style` 已注入 `GameSession`，但地形与风格仍固定首岛默认（多岛加载未做）；`--start=boat` 已生效（出生即在船上、Sailing 模式）；
  - 以上属于「P1 内容已齐并获用户实机复测（2026-12-28 14:12）」；**P1.5 主角已于 2026-12-29 02:30 完成（离线烘焙 `hero.sihero` + 逐帧顶点动画，实机出图正常，交互手感待复测）**，P2 第一关流程仍有 V-16~V-19 收尾，**不要按「第一关已完成」对外演示**。
- **主角模型与动画**：当前只有程序化的 Q 版占位网格（`Props::AppendHeroMesh`，无动画）；已选定 KayKit Knight（CC0）并写好详案 `docs/PLAN_HERO.md`，**尚未开工**。
- **渲染预算仍是 M7 数据**：路线 A/B/C 合入后的实测（新增 `WakeConstants`、`NavOverlay` 批次、`WorldRuntime` 更新）尚未回填 §6 与 `docs/PERFORMANCE.md`。
- **D3D12 调试层**：本机缺少 `d3d12SDKLayers.dll`，`D3D12GetDebugInterface` 返回
  `DXGI_ERROR_SDK_COMPONENT_MISSING`，程序自动降级并打 WARN；装 “Graphics Tools” 可选功能即启用。
- **界面语言（中文）**：HUD 性能面板与导航叠层（罗盘 / `[E]` 提示 / 事件横幅 / `M` 海图）文案已全部中文化，集中在 `src/ui/UiText.h`。位图字体为 ASCII 5×7 点阵 + 运行时用 GDI（`gdi32`，系统自带）光栅化的宋体 12/16/24 px 非抗锯齿点阵（每字 3 档，按字号自动选档，1024×1024 R8 图集，最多 468 个汉字；`UiText::Vocabulary()` 自动收集用到的汉字）。系统缺中文字体时启动打 WARN 并降级显示 `?`（日志与错误弹窗仍为中文）。契约字段（如 `promptKey = "LIGHT"`）保持英文，只在显示层映射为中文。
- **地形为统一密度网格**（2m 一格）：M1 为保证无缝先关掉了 LOD，动态 3 级 LOD + 接缝吸附在 M2/M3 补。
- **海面是全屏解析面**：M2 换成了视线与 y=0 平面求交的解析水面（不写几何深度、没有真实折射与顶点位移，波浪只体现在法线/泡沫上）；海床与近岸由主深度采样驱动深度分层色与白沫，焦散画在 Terrain 着色器里。真正的折射/Gerstner 位移留给后续里程碑。
- **云分两层**：Sky.hlsl 的云穹是天空方向穹顶上的 FBM 密度层；CloudPass 的 7 朵云团是 billboard（不写深度、只做深度测试，会被山体遮挡），造型为 9 个圆形云团的密度场并集 + 低频域扭曲 + 平底裁切，光照由场梯度伪法线切两阶 Cel。
- **植被（M3）**：全部程序化低模 + 实例化（单次 `DrawIndexedInstanced`/类），无 LOD、无视锥/距离剔除——远景 2 万簇草仍全量提交（实测 VEG 仅 0.19 ms，预算内；chunk 剔除留到多岛/大地图阶段再做，见 `docs/PERFORMANCE.md` §7）；风场是纯顶点位移（法线不随摆动变化，树影也不摆）；草簇 20,000 为上限，超过按均匀随机剔除；地形细节法线尚未补（留 M4/M5）。
- **M3 首测（RTX 3060 Laptop，1920×1055，16:50）与调优复核（16:59）**：运行稳定，GPU 1.76 ms / 240.1 FPS / TRI 279,440 / DC 21，VEG Pass 仅 0.18 ms，植被阴影并入 SHADOW（+0.07 ms）。截图见 `docs/screenshots/M3_vegetation.png` 与 `M3_vegetation_closeup.png`。
  首轮问题已修并复核生效：云团由「白边蓝芯」贴片改为亮白主体 + 底部淡蓝紫阴影带 + `fwidth` 抗锯齿；山顶冷灰紫暗斑改为暖浅灰岩（`Terrain.hlsl` 岩崖 + `RampBaker` 行 4/5）；草簇黄绿亮点压暗（Ramp 行 2 顶色、tint 减半、透光 0.55→0.34）。
  复核后仍存在并已修：**近岸沙滩发灰**——splat 实测岸边 G=1.0 确为沙地，但沙滩朝相机的缓坡逆光时半兰伯特偏低，整片掉进冷蓝紫暗阶；`StylizedShade` 加 `celBias` 参数，`Terrain.hlsl` 按沙权重抬色阶（`splat.g * 0.22`），待下一次实机截图确认。
- **道具（M4）**：
  - 网格来自离线烘焙的 `assets/props.siprop`（24 件：23 件 SakuraRally/Quaternius 低模 + 1 件程序化小帆船），**无贴图管线**，颜色来自烘焙时的材质 `baseColorFactor` × 顶点 AO，色阶走 Ramp LUT 行 0（Cel 3 阶）。
  - 摆放规则是确定性的（种子同地形 20261224）：鸟居在山脊最高最平处，水井+小祠在中坡，长椅在沙滩上缘，木拱桥与小帆船在南岸水线，樱花/竹/倒木/石灯/地藏/石墙/栅栏围绕地标点缀，芦苇沿方位走到水线；共 26 实例 / 13 种网格。**没有运行时碰撞与可交互**，属于场景装饰。
  - 细描边是 inverted-hull（CULL_FRONT 背面壳外扩 `0.022 m × 实例系数`，不写深度），世界空间固定厚度：近景约 1~2 px，拉远会细到看不见；只对 13 种实例化道具生效，植被/地形不描边。`O` 键可开关。
  - 接触阴影是每个落地道具脚下一张贴地 3×3 网格的 alpha 混合暗斑（不写深度、不做遮挡计算），不是阴影贴图；真实投影仍由 CSM 负责（道具 13 种网格 × 3 级联并入 SHADOW）。
  - 小帆船随波是升沉+横摇+纵摇三个正弦近似（`instBob`），不采样海面高度；樱花/竹/芦苇梢部有风摆（`instSway`，局部 y>1.1 m 起弯，同植被风向），其余道具静止。
  - 道具不做 LOD / 视锥剔除；地形细节法线在 M5b 已补（`Terrain.hlsl` 两层程序化微起伏，见下）。
  - **比例（M4.5 调整）**：M4 首测后整体放大约 1.5 倍——鸟居 1.6 / 木拱桥 1.6 / 小帆船 1.55 / 水井·小祠·长椅·地藏·石墙·栅栏 1.5 / 石灯 1.35~1.45 / 樱花 1.35~1.68 / 竹 1.4~1.65 / 倒木 1.35~1.72 / 芦苇 1.25~1.85，摆位偏移与接触阴影半径同步放大；木桥木材单独提亮 1.55×（`PROP_GAIN`，见 ASSETS）。
- **岩石（M4.5 修复）**：M3 岩石（20 面 icosahedron）的三个角用了不同的噪声种子，共享角点位移不一致，实机看是裂开的碎片；已改为只依赖方向的统一扰动（水密）+ 细分 1（80 面）+ 压平底部，逐面平面法线保留块面感。岩石 141 块，三角 2,820 → 11,280。
- **海水（M4.5，风之杖 HD 风格）**：仍是全屏解析平面（无几何位移），靠着色器做动态：Voronoi 泡沫格网（`cell = 34 m`，域扭曲 + 漂移，格网线白沫 + 宽一档的深蓝暗环，覆盖成片出现，浅水淡入）、3 组长波的 Cel 涌浪色带、顺风拉长的稀疏白浪、岸线同心泡沫环（0~3 m 水深）、小船周围脉动泡沫环（`PerFrameConstants.waterFx`，半径 = 2.55 × 船缩放）。船泡沫环目前只跟一艘船；水面不描边；泡沫/白浪强制不透明。
  **屏幕空间稳定（17:53 低角度复核修复）**：所有高频花纹都按像素在水面的世界足迹（`footWorld = max(fwidth(P.x), fwidth(P.z))`）与 Voronoi 边距离场足迹（`aa = fwidth(ve.y)`）做抗锯齿并淡出——格网线宽改为 `max(aa*1.30, 0.0045)`（屏幕空间恒定约 2.6 px 细线，不再随距离变粗成粗白条）、`aaFade` 在胞元小于约 20 px 时整块淡出、线色改淡青白单独混合；白浪改粗短且掠射角淡出；岸线细泡沫与涌浪硬边按足迹淡回平滑值，地平线不再碎成噪点。因此格网只在近景/俯视时出现，远海只剩干净的 Cel 色带。参考、调参与透视预览见 `docs/WORKLOG.md`「M4.5 复核」与 `docs/assets/preview_water_ww_low.png`。
  **远景海面补强（M5a，18:50 首版 → 19:05 实机复核回调）**：默认 400 m 机位下离岸稍远就变成平涂蓝、到地平线被洗成浅色平面。改为多尺度 LOD：`SwellField` 分**近/中/远三组**顺风方向波（λ≈60/190/470 m，波峰线横跨风向并带横向弯曲），按像素足迹 `w = 1 - smoothstep(0.09, 0.30, foot·k)` 逐级交棒（约 600 m、1000 m，远波撑到雾线），Cel 色带幅度 0.94~1.08 + 波峰偏青 + 亮青边 + ±3% 深海低频起伏；白浪为近/中两层 `WindStreak`（横向频率 0.24 / 0.095，阈值边宽 `0.022 + 0.30·foot·fv`，足迹一大整层退场、不糊），远海由**波峰白冠线**承担（`swellN` 在 0.78 的等值线，线宽按 `fwidth(swellN)` 屏幕恒定 ≈2~3 px，再由沿风向大块噪声打散成断续白冠）；泡沫格网仍是近景点缀（淡出 120~340 m，`cov` 0.25~0.60 让线条连续）；菲涅尔反射改为风之杖式（`lerp(base*1.18, skyRefl, 0.34)`，掠射角保留海水本色）；`WaterFog` 减到 1.15 指数并混向偏蓝的 `seaHaze`（不是 `skyHorizon`），地平线处海比天深一档形成干净海天分界；深水 alpha 0.94 → 0.985。首版把格网放到 420~900 m、白浪阈值随足迹放宽、加宽带白冠后实机出现「碎冰网 + 浅色糊斑」，已按离线消融回调（见 WORKLOG「M5a 远景海面复核」）。预览 `docs/assets/preview_m5a_farwater.png`。
- **后处理（M5a，`PostPass` + `Post.hlsl`）**：场景全部先画到 RGBA16F 的 HDR 中间目标，再走 3 个 Pass——`SSAO`（半分辨率 R8，由主深度重建世界点/法线，12 采样半球 + 交错梯度噪声旋转 + 3×3 深度双边模糊；半径 `clamp(distCam*0.006,1,4)` 米，550~950 m 淡出）→ `BLOOM`（**按亮度**软膝阈值 0.82 / 膝宽 0.14 预过滤到 1/2 分辨率，再降采样到 1/4、1/8、1/16，逐级 3×3 tent 加法累加上采样，强度 0.38）→ `POST`（`scene × AO + bloom` → 线性化 → 曝光 0.92 → ACES → 显示空间 → 对比 +6% → 饱和 `1.06 + 0.70·smoothstep(0.58,0.94,亮度)` 高光回补 → 抖动）。HUD 画在色调映射后的后台缓冲上，不受 Bloom/ACES 影响。
  - **色彩空间**：着色仍是**显示参考色**（不是物理线性光照），只在色调映射这一步按「显示色 → 线性 → ACES → 显示色」处理；这是为了保住 M1~M4.5 调好的色板，ACES 主要负责高光滚降（Bloom 叠加后可 >1）与轻微提亮。真正的全线性工作流后续视需要再切。
  - SSAO 是**深度近似**（无独立法线缓冲）：由 `cross(ddy, ddx)` 重建法线，法线在天空早退之前求值以保证导数处于统一控制流；水面不写深度，所以海面本身不吃 AO（只有透过浅水看到的浅海床会被压暗）。默认强度 0.80，可用 `N` 关掉对比。
  - **高光去饱和的补偿（M5a 实机复核）**：ACES 会把高亮一起压向白色——青蓝天空与白云亮度接近，天空被洗成淡青白（纯蓝天饱和度 0.36 → 0.28）、云对比变弱；同时 Bloom 原先按 `max(r,g,b)` 取阈值，天空 B 通道接近 1 导致整片天空自己发光。现改为：① Bloom 按亮度取阈值（天空亮度约 0.83 基本不参与，只有白云/白沫/高光发光）；② 色调映射后按亮度回补饱和度（中性白不受影响）。对比图见 `docs/assets/preview_m5a_sky.png`。`B` 可关 Bloom；后处理链路固定 10 次全屏绘制（SSAO 2 + Bloom 7 + 合成 1），关闭效果时仍执行但强度置 0，便于 A/B。
  - **M5b（TAA + 全屏深度/法线描边 + 地形细节法线）**：详见 `docs/WORKLOG.md`「M5b」「M5b 首轮实机复核」「M5b 实机确认 + 收尾」；`T` 开关 TAA、`O` 开关描边。TAA 用 Halton(2,3) 16 相位 ±0.5 px 投影抖动 + 上一帧未抖动 `prevViewProj` 重投影 + 3×3 邻域 AABB clamp + 视深/位移校验，历史乒乓为两张 RGBA16F（rgb 颜色、a 归一化视深），Bloom 与合成改读 TAA 结果。Pass 顺序：`0 SHADOW → 1 SKY → 2 TERRAIN → 3 PROP → 4 OUTLINE → 5 VEG → 6 WATER → 7 CLOUD → 8 TAA → 9 SSAO → 10 BLOOM → 11 POST → 12 HUD`。**全屏描边在 PROP 之后、VEG 之前执行**：此时主深度里只有地形 + 道具，草叶 / 树冠不在深度里、不会被整株描成墨色（首轮把描边放在最后，1~2 px 的草叶全被描黑，已重排修复）；地形细节法线梯度幅值收敛到 0.085 / 0.070（首轮误把梯度当 1~2 的坡度，实机把岩石/草地切成细长亮纹，已修）。**23:08 四图复测确认通过**：TRI 311,662 / DC 98 / GPU 2.10~2.42 ms / FPS 228.8~240.3（OUTLINE 0.03~0.25、TAA 0.10~0.11、SSAO 0.11~0.16、BLOOM 0.07、POST 0.06 ms）。**2026-12-25 补修**：TAA 相位改为只在相机移动时推进、静止时冻结（此前静止画面逐帧 ±0.5 px 摆动看起来像“镜头微抖”）；同时回退了尝试性的 M6 环境调参面板，场景固定、HUD 只保留相机操作提示（见 `docs/WORKLOG.md`「M6 取消 + TAA 静止微抖修复」）。
- **M2 首轮实机画面（RTX 3060 Laptop, 1920×1055，调优前）**：运行稳定（GPU 1.59 ms / 248 FPS）。该截图采集时默认俯角 41° > 半 FOV，地平线在屏幕外，画面里没有真实天空，云也看不到（顶部灰白是远海被雾化的结果）；近岸白沫偏连续白带、海面细碎高光偏密。
  已做 M2 观感调优：默认机位改 15.5° 俯角 / 51.6° FOV 露出 0~10° 天空带；天空渐变与色板、云穹覆盖与淡出、云团位置与硬边、白沫断续斑块、海面高光收敛（详见 `docs/WORKLOG.md`「M2 观感调优」）。

## 8. 仓库边界

本仓库**只包含 StylizedIsland**。旧的课程项目（IslandTycoon + `d3d12book_2ed-main` 框架）与本工程
**没有任何代码复用**，已整体归档到 `D3d12小组作业\资源\` 下的 `legacy_island_tycoon/`（仓库外，不参与本仓库构建）。
两者唯一的共同点只是同一台机器上的 Windows SDK / DXC 工具链。

## 9. 上传到 GitHub

```powershell
# 本机 git 不在 PATH 上，可直接用 VS2022 自带的 git（v2.53）：
$git = "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\TeamFoundation\Team Explorer\Git\cmd\git.exe"

& $git init
& $git add .
& $git commit -m "feat: M0-M1 skeleton + procedural terrain, sky and CSM"
& $git branch -M main
& $git remote add origin https://github.com/<你的账号>/StylizedIsland.git
& $git push -u origin main
```

`.gitignore` 已排除 `bin/ obj/ build/ .vs/ *.log`，仓库里只会有源码、着色器、脚本与文档截图。
