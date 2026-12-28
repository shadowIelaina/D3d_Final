# 项目进度交接（StylizedIsland / 风之屿）

> 给组员看的速览：现在做到哪、哪些已完成、哪些没做、怎么跑起来、已知问题。
> 详细内容见 [README.md](../README.md)（总览与实机数据）、[docs/PLAN.md](PLAN.md)（技术方案 + §9 玩法路线）、[docs/WORKLOG.md](WORKLOG.md)（逐轮记录与踩坑）、**[docs/ROADMAP_V2.md](ROADMAP_V2.md)（2026-12-27 起的新计划：第一关可玩化 + 赛璐璐阴影方向）**、**[docs/PLAN_HERO.md](PLAN_HERO.md)（主角换 KayKit Knight 的模型/动画接入详案，阶段 P1.5；已定模型未开工）**、[docs/COLLABORATION.md](COLLABORATION.md)（接手必读：Pass 布局 / 常量偏移 / 根签名）、[docs/PERFORMANCE.md](PERFORMANCE.md)（M7 性能预算 / 显存 / 设备丢失演练）、**[docs/WORKSTREAMS.md](WORKSTREAMS.md)（M8+ 三条并行工作路线 A/B/C、接口契约与 GitHub 协作规范）**。

> **维护要求**：任何提交 / 合并（代码、着色器、资产、计划、文档）都必须同步更新根目录 **`README.md` §1「当前状态」表 + 文首「最后更新」行**，并在本文件与 `docs/WORKLOG.md` 留下记录；提 PR 按 `COLLABORATION.md` §7 自检清单逐条勾选，状态没同步不合入。

最后更新：2026-12-28 14:20（**✅ 用户实机复测通过（2026-12-28 14:12，反馈「目前你说的我都能验证了」）**：石灯唯一可交互 + 按 `E` 点亮纸窗暖橙发光 + `R` 回石灯、地藏等装饰按 `E` 无反应属正常、原神式鼠标自由视角（鼠标移动直接转镜头、无需右键）、`M` 海图 / `Tab` 漫游 / 失焦自动释放光标、`--start=boat` 航行与回正均正常；唯一反馈「鼠标左右转向反了」已修（`a82a638`：`m_followYaw += dx·kFollowYawPerPixel`）。** 本轮未单独复测：`1_rock_01` 击碎岩石、`1_block_01` 推石块到槽、发现横幅/音效听感、`--island 2`。此前（14:10）：**石灯交互修复 + 原神式鼠标自由视角（用户反馈「图中右边那个不是石灯/石灯无法交互」与「镜头要随鼠标移动转动，类似《原神》」）**：① 删除 `Props::Place()` 全部 7 个装饰石灯（与唯一可交互石灯同款外观却按 `E` 无反应，是「找不到/误认石灯」的根因），场上只剩唯一可交互石灯，并把 `island_01.ini` 的 `1_lantern_01` 从水井旁 `(79,-7)` 迁到出生上坡主路径旁 `(-20,134)`（出生后朝岛心约 15 m 即见 `[E] 点灯`）；`lantern_glow` 重做为六边形发光罩（半径 0.218 / y 1.095~1.485 / HDR 暖橙 `1.7,1.05,0.40`），与灯体同落点同缩放，点燃后整扇纸窗透出暖橙光；② `Window` 启 Raw Input（`RegisterRawInputDevices` + `WM_INPUT` → `Input::OnMouseDelta`）+ `SetActiveCapture/ApplyMouseCapture`（游玩态持续捕获光标：隐藏 + 居中；海图 / `Tab` 漫游 / 失焦 / 非前台自动释放）；`Camera::UpdateFollow` 重写：鼠标增量直接转 yaw/pitch（`0.0032` / `0.0026` rad/px，单帧 ±200 钳制），**无需按右键**；俯仰 `[-0.30, 1.35]`，`ClampFollowPitchToGround` 抬头贴地/入水自动抬回；**步行镜头完全由玩家控制不回正**，航行鼠标空闲 2.2 s 后缓慢回正到船尾；`Renderer::WantsMouseLook()` 闸门 + `main.cpp` 每帧 `SetActiveCapture`。Release 0 warning、离线 `--dump-world/--verify-route PASS`、3 种启动冒烟 PASS（「Raw Input 鼠标已启用」「交互物实体 1_lantern_01 @(-20.0, 134.0) h=4.65」）、`SendInput` 鼠标注入 + 截图验证通过（右移 120 px → camYaw 2.993→2.609，按 `E` 触发 `1_lantern_01 LIGHT` 后纸窗变暖橙），**待用户实机复测**。此前：**第三人称角色转向修复（用户反馈「只能朝一个方向前进」）**：`PlayerController` 原用自身 `yaw`（仅交互 `FaceToward` 时变）旋转输入，角色永不转身、A/D 仅横移；现改主流第三人称 camera-relative 移动（`SetViewYaw(NavState.viewYaw)`，W 朝屏幕里 / A·D 朝画面左右 / S 朝镜头回来）+ 朝向 16/s 最短弧指数平滑转身（90°≈0.12 s、180°≈0.19 s，被挡也转身）；出生/`R` 重置面向岛心；`GameSession::Update` 每帧注入视角朝向、`Renderer` 启动写入首帧 `viewYaw`；Follow 相机步行移动中不自动回正、停步/站立后回正到背后（防相机相对输入绕圈）。Release 0 warning，临时探针 + `PostMessage` 按键注入已验证 D/W/A/S 四向位移与转身、停步回正，探针已移除；冒烟通过。此前：**P1 世界运行时接线（V-07~V-11）代码已完成，Release 0 warning、启动冒烟与离线校验通过，待用户实机复测**：`WorldRuntime` 接入 `Renderer`/`GameSession`（`LoadIsland(1)`、ini seed 生成地形、`BuildIslandCpu(&terrain)` 烘焙海图/初始化 3 个交互物）；`PlayerController`/`BoatController` 改走 `QuerySurface`；交互物实体化（石灯 `stone_lantern`+`lantern_glow`、岩石 `rock_block`、石块 `stone_block`）与 XZ 碰撞；`E` 优先触发最近可交互物（角色自动面向）否则上下船；事件语义理顺（Break/Push 改发 `InteractableChanged` param 0/1/2，不再 `Collected`）；`NavState` 填全（提示/目标/真实海图底图·迷雾·地标/`viewYaw`/`showCompass`）；开局「发现新岛」横幅、迷雾揭示与地标发现、`R` 回最近石灯；**码头/出生点从东岸陡滩 (59.6,135.2)/(60.6,133.5) 迁到西南缓滩 `spawn(-22,149)` / `dock(-22,151.3)`**，并修 `Props::Place()` 清 `hero` 实例、船实例全模式跟随 `BoatPose`、`PlaceAt` 船头朝外海。此前：**P0 止血（V-01~V-06）与 P0.5 漫游镜头（V-38~V-42）/非漫游导航恢复均已获用户实机确认（「已正常」）**；路线 A/B/C 已合入 `main`）。

---

## 一、一句话现状

原生 **D3D12 + SM 6.x / DXC** 从零手写的程序化海岛 Demo，画风 = 二次元风格化（原神式 Cel 色阶 + 收敛高光）融合 **《风之杖 HD》**（卡通动态海水 + 圆润夸张道具比例）。**渲染里程碑 M0 ~ M5b 全部完成并实机确认**（HDR + SSAO + Bloom + ACES + TAA + 全屏深度/法线描边 + 地形细节法线 + 多尺度远海）。**M6（HUD 环境调参面板）经讨论取消并已回退**：后续按游戏做，场景固定、太阳/天空/雾/风/水参数写死，不做运行时环境调参；动态天气留到后续再议。**M7 性能收口代码与文档已完成**（`docs/PERFORMANCE.md`、HUD `VRAM` 读数、`F9` 设备丢失重建演练），待实机演练确认。

**路线 A / B / C 已全部交付并合入 `main`**（A = 角色/相机/驾船，B = 世界数据/地图烘焙/交互物，C = 罗盘/海图 UI/音效占位），**P0 止血（V-01~V-06）与 P0.5 漫游镜头（V-38~V-42）及非漫游导航恢复均已获用户实机确认**：默认真实玩法 + Follow 相机、交互键统一 `E`、导航叠层常驻并读 `GameSession::Nav()`、`mapOpen` 单一状态机、`Tab` 进出 Orbit 自由相机、`Esc` 三层。**P1 世界运行时接线（V-07~V-11）已完成并获用户实机复测通过（2026-12-28 14:12）**：`WorldRuntime` 接入 `Renderer`/`GameSession`，`QuerySurface` 替换角色/船地形查询，交互物实体化+碰撞，`NavState` 填全（真实海图/迷雾/地标/提示/目标/`viewYaw`），`E` 触发点灯/击碎/推石块，码头与出生点迁至西南缓滩（东岸旧点不可走）；随后 **第三人称相机相对移动 + 平滑转身**（`83c3c01`）、**石灯唯一化 / 迁至出生上坡 `(-20,134)` / 纸窗六边形发光罩** 与 **原神式鼠标自由视角**（`45246e3`）、**水平转向取反**（`a82a638`）均已实机确认（石灯点灯发光、鼠标直接转镜头、海图/漫游/失焦释放光标、航行回正均正常；本轮未单独复测：击碎岩石、推石块到槽、横幅/音效听感、`--island 2`）。下一步 **P2 第一关流程** / **P1.5 KayKit Knight**，详见 `ROADMAP_V2.md`。

## 二、怎么跑

```powershell
# 最省事：双击仓库根目录 一键启动StylizedIsland.bat（编译 Release 并启动，**默认真实玩法**：Follow 相机 + WASD 移动 / E 交互 / M 海图）
# 路线 C 假数据演示（带 --demo-ui）：一键启动StylizedIsland.bat /demo（/plain 等无参别名仍为真实模式）
# 只编译：一键启动StylizedIsland.bat /buildonly，或在 StylizedIsland 目录内
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Configuration Release
```

- 环境：Windows 10 2004+/11、VS 2022（MSVC v143, C++20）、Windows SDK 10.0.26100、支持 D3D12 FL 12_2 的显卡。**零第三方依赖**（不用 ImGui / DirectXTK / d3dx12 / D3D12MA；HUD 为自绘位图字体：内嵌 ASCII 5×7 点阵 + 运行时 GDI 宋体 12/16/24 px 中文点阵，界面文案集中在 `src/ui/UiText.h`）。
- 新增 `.cpp/.h/.hlsl` 必须登记进 `StylizedIsland.vcxproj`；着色器在 `shaders/`，编译后由 PostBuildEvent 同步到 `bin/shaders/`；道具数据在 `assets/props.siprop`（由 `tools/bake_props.py` 离线烘焙）。
- 实测机：RTX 3060 Laptop，1920×1080，Release：**TRI ≈ 311,600 / DC 98 / GPU ≈ 2.1~2.6 ms / CPU ≈ 4~7 ms / 显存估算 ≈ 150 MiB**（M7 实测；完整预算表见 `docs/PERFORMANCE.md`）。

### 当前按键（HUD 上有提示）

| 键 | 作用 |
|---|---|
| WASD / Shift | 角色移动 / 冲刺（Sailing 时为船的推进与转向） |
| 鼠标移动 / 滚轮 | 相机自由视角（原神式：游玩态光标常驻捕获，鼠标直接转镜头，俯仰 -17°~77°，向上看贴地自动抬回）/ 推拉（默认 Follow 跟拍角色/船；步行不回正，航行鼠标停 2.2 s 后回船尾；开海图 / `Tab` 漫游 / 失焦时释放光标） |
| **E** | **交互**：上船 / 下船（P0 V-04 统一；P1 起接点灯 / 击碎 / 推动） |
| R | 游玩态：回存档点 / 重置场景（Follow 下相机直接复位到角色身后）；**漫游态**：相机复位到进入漫游时的机位（不重置存档） |
| M | 开 / 关实时海图（开图冻结操控与相机；图内：滚轮缩放 0.5~3× / 左键放钉或拖动 / 右键删钉 / 方向键平移；漫游态忽略） |
| **TAB** | **进入 / 退出漫游镜头**（Orbit 自由相机：`WASD` 平移 / `Shift` 加速 / `Q` 降 `E` 升 / 左键或右键拖拽旋转 / 滚轮推拉 / `R` 相机复位 / `TAB` 或 `ESC` 返回；隐藏罗盘/提示/箭头/横幅；海图打开 / 上下船过渡中忽略） |
| F1 / V | 显隐调试面板（`--demo-ui` 下默认收起；展开时罗盘/横幅自动下移让位） / 垂直同步 |
| **O / B / N / T** | **描边 / Bloom / SSAO / TAA 开关（对比用）** |
| F9 | 设备丢失恢复演练：重建全部 GPU 资源（调试用，不显示在 HUD） |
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
| **M7** | **性能收口**：`docs/PERFORMANCE.md`（目标 vs 实测、Pass 耗时表、显存拆解 ≈ 150 MiB、已知瓶颈）；HUD 新增 **`VRAM … MB`**（DXGI `QueryVideoMemoryInfo` 本地段进程用量，每 0.5 s 刷新）；设备丢失重建收敛为 `Renderer::RebuildGpuResources(waitForGpu)`，新增 **`F9`** 手动演练与 **`--test-device-lost`** 自动重建 3 次 | 🚧 代码/文档完成 + 编译通过（09:35），待实机 `F9` 演练与 `VRAM` 实测回填 |

当前 Pass 顺序（M5b）：`0 SHADOW → 1 SKY → 2 TERRAIN → 3 PROP → 4 OUTLINE → 5 VEG → 6 WATER → 7 CLOUD → 8 TAA → 9 SSAO → 10 BLOOM → 11 POST → 12 HUD`（描边在植被之前执行，草/树不进深度、不被描黑）。
GPU 分项（M7 实测，ms）：SHADOW 0.29 / SKY 0.10 / TERRAIN 0.58 / PROP 0.00 / OUTLINE 0.03 / VEG 0.19 / WATER 0.69 / CLOUD 0.04 / TAA 0.10 / SSAO 0.11 / BLOOM 0.07 / POST 0.06 / HUD 0.01；整帧 2.60 ms（TRI 311,589 / DC 98 / CPU 6.78 ms / FPS 142.1）。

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
| V-11 | `GameSession::Update` 按 `E`：OnFoot 且 `m_world` 先 `NearestAvailable(x,z)` → `PlayerController::FaceToward` + `Trigger(idx,pose)`，成功则跳过上下船；`ResetToSavePoint`：`LastSavePoint` 有则回石灯旁（朝岛心 1.4 m 避让碰撞），否则出生点；差异：推石块无 0.3 s 缓动/音效（瞬时推进 1.6 m） | ✅ 编译通过；**点灯/击碎/推石块/`R` 待实机** |

> 实测发现并修复：**东岸旧 `dock(59.6,135.2)/spawn(60.6,133.5)` 一带全段 `QuerySurface::walkable=0`**（沙滩坡度 > 38°，`spawn` 本身 walkable=0、朝岛心 2 m 处 h 1.02→4.61），旧逻辑下角色出生即被坡度阻挡无法行走；改为西南缓滩 `spawn=(-22,149)`（h0.81 walkable）、`dock=(-22,151.3)`（depth1.08）、`boat_01` 地标同步迁移；`--verify-route` 陆地覆盖率 100%，离线 BFS（0.5 m 网格 walkable）从 spawn 可达山顶、3 交互物、4 地标。另：`PlaceAt` 船头改朝外海避免起步顶浅滩搁浅；Renderer 任何模式都用 `BoatPose` 更新船实例（否则步行态船留在 `Props::Place` 自动摆位）。**未做**：推石块缓动/音效、`m_saveX/Z` 与 `LastSavePoint` 双向同步、多岛、收集物 `Collected`。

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
| P1.5 主角模型与动画 | KayKit Knight 离线烘焙 `hero.sihero`、`HeroAnim`、三 Pass 同源姿态（H-04 清 hero 实例 bug 已在 P1 提前修） | ⬜ 计划完成（`PLAN_HERO.md`），未开工 |
| P2 第一关流程 | `GameFlow` 状态机、开场运镜、石灯存档、击碎岩石、推石块、登顶结算、8 收集物、重开复位（V-19） | ⬜ 待开工 |
| P3~P5 画面与收口 | 赛璐璐阴影 Tier1/Tier2（软阴影、三级阴影色阶、水面接收阴影、点光）、打磨与文档（V-20~V-37） | ⬜ 待开工 |

## 五、已知问题 / 当前局限（如实）

1. **M5b 已收尾**：23:08 四张复测确认两处回归（草/树被描黑、近景地形流纹）全部消失；首轮问题截图保留在 `docs/screenshots/M5b_review1_*.png` 作对照。后续若再调：描边灵敏度/强度、TAA 历史权重（0.90）与地形细节幅值（0.085/0.070）见 `WORKLOG.md`「M5b 可调参数速查」。
1b. **TAA 静止微抖（25 日修）**：TAA 的 16 相位 Halton 抖动在相机静止时仍逐帧循环，±0.5 px 的亚像素摆动看起来像“镜头在抖”。现在相位只在**相机运动**（未抖动 viewProj 与上一帧不同）时推进，静止即冻结，画面稳定；`T` 关掉 TAA 同样无抖动。
1c. **M6 已回退**：不提供运行时环境/画质调参面板（场景固定）；`1/2/3` 与方向键改太阳的功能一并移除，`R` 在真实玩法下为回存档点（Follow 下相机同步回角色身后）。
1d. **M7 待实机演练**：`F9` / `--test-device-lost` 的设备重建路径只在本机编译通过，尚未实机跑过；VRAM 读数是进程本地段总量（含驱动开销），不是单资源精确值。实录后把数字回填 `docs/PERFORMANCE.md` §8。
1e. **P0 已实机复测（2026-12-27 18:51 用户确认：启动正常、本轮功能基本可用）**：Release 编译 0 warning；默认 Follow 相机（Pitch 0.27/0.30、距离 6/15 m）、`E` 上/下船、`M` 开图（真实模式底图/提示为占位或「海图数据加载中」，属预期，P1 补）、`Esc` 先关图再退出、`C` 过渡期切 Orbit、`--start=boat` 出生在船上、HUD 新文案（`island.log`「中文点阵就绪: 197 个汉字 × 3 档」≤ 468）均已跑通。已知取舍：迷雾重传走 `Uploader`（内部 `EndAndWait` 阻塞等 GPU），海图打开/迷雾变化时可能有一次性 ~1 ms 级提交抖动；真实模式 `NavState` 的 `viewYaw/prompt/objective/map` 仍空（P1 V-10）；`hero` 实例被 `Props::Place()` 清空，主角是否渲染待 P1.5 H-04 修。
1f. **启动脚本已修（2026-12-27 18:45）**：P0 重写的根 bat 在 `if defined DEMO (...) else (...)` 的 `echo` 文案里带了未转义括号，cmd 解析到该处报「此时不应有 ...」直接中止（build 已完成但 exe 从未启动、无日志）→ 已去掉括号并复测通过（离线 `--dump-world` exit 0、GUI 启动后进程正常响应、日志回写）。同时启动流程改为把 `bin\` 镜像到 `%LOCALAPPDATA%\StylizedIsland\run` 再启动（项目目录内 exe 在受限会话会被拒绝启动：`exit 5`、无窗口无日志），退出后把 `island.log` 拷回 `StylizedIsland\island.log`；`timeout/tasklist/find/robocopy/powershell` 改为 `%SystemRoot%\System32` 绝对路径，避免 Git Bash 的 PATH 抢先。**18:51 用户实机确认启动正常、本轮功能基本可用**。
1g. **P0.5 漫游镜头待实机确认（2026-12-27 19:25）**：Release 编译 0 warning；沙箱启动冒烟通过（进程标题正常、响应、日志「默认相机 Follow；TAB 漫游镜头」、中文点阵 201 字 ≤ 468），但 Tab 进出漫游 / 无跳镜 / 漫游键位只动相机（角色船计时不动）/ 漫游中 `R` 不复位存档点 / `Esc` 三层 / HUD 无残影 / 720p·1080p·1440p 徽标操作行 / `--demo-ui` 下漫游 均需实机手测。已知取舍：退出漫游为瞬时原位恢复（未做 0.2~0.25 s 平滑）；漫游中 `E` 为升（不交互），`M`/交互/`R` 存档全部忽略；相机键位由 `Camera::UpdateOrbit` 直接读原始输入。
1h. **真实模式非漫游导航恢复（2026-12-27 19:45）**：……（见 WORKLOG）。**该项已由 P1 V-10 取代并填全**：`showCompass=true`、`viewYaw`=相机视线、提示（交互物/`BOARD`/`LAND`）、目标（交互物/船/岛心）、`map` 真实海图均来自 `WorldRuntime`；用户已反馈「已正常」。
1i. **P1 世界运行时接线（2026-12-27 20:05，代码完成、待实机复测）**：Release 0 warning；启动冒烟通过（`P1/V-07 世界就绪：岛 1 seed=20261224 交互物=3 海图=已烘焙`、`出生点取自岛数据：角色 (-22,149) h=0.81 walkable=1 船 (-22,151.3) depth=1.08`、`交互物实体` 3 个、`道具 GPU 缓冲：28 件网格 / 31 实例`、中文点阵 201 字 ≤ 468）；离线 `--dump-world PASS（地标 4 个）`、`--verify-route PASS`（spawn→dock 2 m、dock→summit 167 m 陆地覆盖率均 100%，light/break/push=1/1/1 模拟事件链通）；临时 BFS（0.5 m 网格 walkable 四邻域）从 `(-22,149)` 可达 210,160 格，山顶 / 3 交互物 / 4 地标全部可达（≤0.35 m，船地标 1.72 m）。**关键修复**：东岸旧 `(59.6,135.2)/(60.6,133.5)` 一带沙滩坡度 >38° 整段 `walkable=0`（角色出生即卡住），码头/出生点/`boat_01` 迁至西南缓滩；`PlaceAt` 船头朝外海防起步即搁浅；船实例全模式跟随 `BoatPose`；`Props::Place()` 不再清 `hero` 实例。**已知未做/取舍**：推石块无 0.3 s 缓动与音效（瞬时 1.6 m）；`ResetToSavePoint` 的 `m_saveX/Z` 未与 `LastSavePoint` 双向同步；石灯仅 `(79,-7)` 1 个可交互实例；`--island 2` 仍 clamps 到首岛（多岛未做）；`--start=boat` 新码头出发向深水航行已获用户确认（2026-12-28 14:12）；`1_rock_01` 击碎岩石与 `1_block_01` 推石块本轮未单独复测。**→ 2026-12-28 14:12 用户实机复测通过（「目前你说的我都能验证了」）。**
1j. **第三人称角色转向修复（2026-12-28 13:40，用户反馈「角色只能朝一个方向前进」）**：根因在 `PlayerController::Update`——移动方向用角色自身 `m_yaw` 旋转输入，而 `m_yaw` 只在 `FaceToward`（交互）时变化，平时恒为初始值：结果 W/S 沿世界固定轴前后、A/D 只是横移、角色永不转身。改为主流第三人称做法：① **相机相对移动**：`SetViewYaw(NavState.viewYaw)`（Renderer 每帧相机更新后写回、启动时写入首帧），`viewYaw` 为相机视线水平朝向，`forward=(sin v, cos v)`、`right=(cos v, -sin v)`（LH），W 朝屏幕里、A/D 朝画面左右、S 朝镜头回来；② **平滑转身**：期望朝向 `atan2(dirX, dirZ)` 以 16/s 指数趋近（最短弧、帧率无关；90°≈0.12 s、95% 的 180°≈0.19 s），被坡度/障碍挡住也转向推动方向；③ **相机回正**：步行态只在没有移动输入时回正到角色背后（停步/站立/交互后），移动中不自动回正——否则"相机追角色朝向"会反馈进相机相对输入，按住 A/D 变成自激绕圈（原神/巫师3 移动时镜头也不自动跟转）；④ 出生与 `R` 重置后面向岛心（`SnapFollowBehind` 后相机在背后，开局正对岛与上山方向；旧默认 yaw=0 朝 +Z 外海）。验证：Release 0 warning；临时 `SI_PROBE_MOVE` 探针 + Python `ctypes PostMessage` 注入按键（已删探针）实测：初始朝向 ≈ 岛心方向（yaw 2.995）；D → 位移方向 = 相机右 `(-0.989,-0.1465)`、朝向平滑转到目标 `-1.718`；停步后 `viewYaw` 收敛到角色朝向（相机回正）；W → 沿相机前 `(-0.961,-0.276)`、yaw 不变；A → 按相机左 `(0.276,-0.961)` 移动、yaw 跨 ±π 最短弧转到 `2.863`；S → 朝镜头 `(-0.138,0.990)` 走、180° 转身到 `-0.139`。已知取舍：角色位移沿期望方向立即结算（朝向只做视觉转身，无侧滑/延迟），无加减速惯性；~~无鼠标常驻视角锁定（RMB 拖拽环视仍可用，松开/停步后自动回正）~~ → 已由 1k 的原神式鼠标自由视角取代（步行不再自动回正）；`--demo-ui` 仅演示 UI，不写 `viewYaw`。**→ 用户实机确认（2026-12-28 14:12）：相机相对移动 + 平滑转身手感正常；其中「停步回正」已由 1k 的原神式自由视角取代（步行不再自动回正）。**
1k. **石灯交互修复 + 原神式鼠标自由视角（2026-12-28 14:10，用户反馈「图中右边那个是石灯吗？无法交互」与「镜头要随鼠标移动转动，类似《原神》」）**： **① 石灯**——用户截图右侧红帽小物其实是 `jizo`（地藏）装饰，不是石灯；真正的石灯（唯一可交互 `1_lantern_01`）原先在 `(79,-7)` 水井旁远离出生点，而 `Props::Place()` 又摆了 7 个同款外观的装饰 `stone_lantern`（鸟居两侧 ×2、小祠旁、长椅旁等），按 `E` 无反应 → 玩家「找不到 / 误认 / 交互不了」。修复：删除全部装饰石灯实例（保留 `rng.Unit()` 消耗保持后续随机序列不变，道具 GPU 实例 27→23；水井小祠旁改为 `jizo`），`1_lantern_01` 迁到出生点 `(-22,149)` 朝岛心上坡约 15 m 的主路径旁 `(-20,134)`（h=4.65，BFS 验证可达）；`lantern_glow` 由「小方块+偏移」改为六边形发光罩（`kR=0.218`、`kY0=1.095`、`kY1=1.485`，贴合灯体纸窗六面，`extra.emissive=1`，HDR 色 `(1.7,1.05,0.40)` 过 bloom 阈值），`SetupInteractables` 让发光罩与灯体同位置同缩放 `scale=0` 待机，`SyncInteractables` 点亮后 `scale=1.45` 显形。**② 镜头**——`Window` 注册 Raw Input（`RegisterRawInputDevices` hwndTarget=主窗口；`WM_INPUT` 过滤 `MOUSE_MOVE_ABSOLUTE`，`OnMouseDelta(lLastX,lLastY)`），新增 `m_activeCapture/m_dragCapture/m_focused` + `ApplyMouseCapture()`：游玩态持续捕获（`ShowCursor(FALSE)` + 居中 `SetCursorPos`），`SetCaptureEnabled(false)`（海图/漫游）与 `WM_KILLFOCUS` 强制释放；`Camera::UpdateFollow` 去掉 `m_returnTimer/m_wasRMBHeld/m_followMoving`，改读 `input.MouseDeltaX/Y`：`m_followYaw -= dx*kFollowYawPerPixel`、`m_followPitch = clamp(+dy*kFollowPitchPerPixel, -0.30, 1.35)`、`m_mouseIdle` 计时，仅航行且鼠标空闲 ≥2.2 s 才以 2.5 rad/s 回正到 `headingYaw+π`；`ClampFollowPitchToGround` 最多 10 次把镜头抬到 `max(terrain, 0)+0.35` 之上；`Renderer::WantsMouseLook()`（`!IsMapOpen() && !RoamMode()`）由 `main.cpp` 每帧 `window.SetActiveCapture()` 驱动。验证：Release 0 warning；离线 `--dump-world PASS` / `--verify-route PASS`；三种启动冒烟（默认 / `--start=boat` / `--island 2`）alive、exit 0、无 ERROR/WARN，日志「Raw Input 鼠标已启用」；沙箱内 `SendInput` 鼠标注入实测 camYaw 2.993→2.609（右移 120 px）→ pitch 0.270→0.526（下移 60 px）→ 左移回移，`W/D` 仍相对 viewYaw 移动且相机不回正；GDI 截图确认出生朝岛心见石灯与 `[E] 点灯`、按 `E` 后六扇纸窗暖橙发光。**已知取舍**：相机只做「高度场贴地抬升」简化碰撞（不做墙体/树干避让）；步行镜头完全不自动回正（纯 PC 派）；灵敏度按 1080p 一屏约 180° 估计的初值，待实机手感确认；`--island 2` 仍加载首岛（原型，P1 范围外）。**14:12 追加**：用户实机确认其余项正常，但水平转向反了 → `Camera.cpp` `UpdateFollow` 改 `m_followYaw += dx * kFollowYawPerPixel`（原 `-=` 符号写反；俯仰与 Orbit 漫游未动），Release 0 warning、冒烟通过，待用户再确认。**待用户实机复测**：出生上坡见石灯可按 `E` 点亮发光、`R` 回石灯旁；对红帽地藏/其他装饰按 `E` 无反应属正常；鼠标移动直接转镜头、俯仰到底不穿地、滚轮缩放；`M` / `Tab` / Alt-Tab 失焦后光标释放、回来自动重新捕获；`--start=boat` 航行鼠标停 2.2 s 后镜头回到船尾。**→ 用户实机复测通过（2026-12-28 14:12，「目前你说的我都能验证了」）；唯一反馈水平转向反了，已按 `a82a638` 取反（`m_followYaw += dx·k`，鼠标右移 = 镜头右转），其余（石灯点灯发光、`R` 回石灯、鼠标自由视角、海图/漫游/失焦光标释放、航行回正、地藏无反应）均确认正常。**
2. 相机默认 Follow 跟拍：**原神式鼠标自由视角（2026-12-28 14:10 起）**——游玩态光标常驻捕获（隐藏 + 居中），移动鼠标直接转镜头无需右键，俯仰 `[-0.30, 1.35]`（约 -17°~77°），向上看相机贴地/入水会自动抬回；步行镜头不回正，航行鼠标停 2.2 s 后回正船尾；滚轮推拉；开海图 / `Tab` 漫游 / 失焦 / 非前台时自动释放光标。`Tab` 漫游镜头切 Orbit 自由相机（WASD 平移 / Shift 加速 / Q 降 E 升 / 拖拽旋转 / 滚轮推拉 / R 复位机位 / Tab 或 Esc 返回），`C` 切相机已移除；**没有手柄支持**。灵敏度/俯仰速率常量为 `Camera.cpp` 的 `kFollowYawPerPixel 0.0032`、`kFollowPitchPerPixel 0.0026`、`kFollowBoatRecenterDelay 2.2`。
3. 小船已可驾驶（路线 A：推进/舵/惯性/靠岸上下船/尾迹泡沫）；`WorldRuntime` 接入后已无真实交互物与事件缺口（P1 V-07~V-11 已完成并获用户实机确认）；`waterFx` 仍只有单个船位泡沫环 + 尾迹。
4. **仍只加载单岛（日式神社岛）**：`island_02` 仅离线校验原型；`--island/--style` 已注入 `GameSession` 但地形/风格固定首岛默认；海图/罗盘已用真实数据（P1），收集物（`Collected`）/第一关目标链待 P2；`R` 是内存重置（无落盘存档）。
5. 远海 / 掠射角 / 草簇 / 细高光已由 M5a 多尺度涌浪 + M5b TAA 与全屏描边处理；**地形细节法线在默认 400 m 机位基本看不见**（按像素足迹淡出，拉近才出现），这是设计如此。
6. 音效为路线 C 的代码合成占位（C-06，待实机听感确认）；无本地化/菜单界面、无设置界面；**没有运行时环境调参/动态天气**（M6 已取消，场景与光照固定，只有 O/B/N/T 四个对比开关）。
7. 俯视 86° 这类极端检查角不是游戏视角，只做了对比度压低，不做完整适配。
8. 性能数据只在 RTX 3060 Laptop / 1920×1080 / Release 下测过（M7 数据，含新叠层的实测待回填）；其他显卡未测。

## 六、给组员的上手建议

- 先看本文件 → 再翻 `README.md` 的截图和 §6 实测数据 → 要改代码前必读 `docs/COLLABORATION.md`（Pass 布局、`PerFrameConstants` 偏移与双端 `static_assert`、根签名、PostPass 的 9 张 RT 与描述符表）。
- 改水面：只动 `shaders/Water.hlsl`，先跑离线预览脚本（`%TEMP%\si_farwater_sim.py`）再实机；`docs/WORKLOG.md`「M5a 远景海面复核」有可调参数速查。**不要**用 `line` 当变量名（HLSL 保留字），**不要**把远处噪声白浪的阈值边宽按足迹放宽（会成大块浅色糊斑），**不要**用波高等值线画白沫（会闭合成长圆环）。
- 改渲染常量：`src/render/FrameConstants.h` 与 `src/scene/SharedTypes.h` 两端必须同步（有 `static_assert` 校验 offset/size）。
- 新增着色器入口：先用 DXC 离线校验（`vs_6_5 / ps_6_5` 与 `6_0` 各一遍），再编译 Release。
