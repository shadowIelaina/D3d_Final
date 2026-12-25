# 项目进度交接（StylizedIsland / 风之屿）

> 给组员看的速览：现在做到哪、哪些已完成、哪些没做、怎么跑起来、已知问题。
> 详细内容见 [README.md](../README.md)（总览与实机数据）、[docs/PLAN.md](PLAN.md)（技术方案 + §9 玩法路线）、[docs/WORKLOG.md](WORKLOG.md)（逐轮记录与踩坑）、[docs/COLLABORATION.md](COLLABORATION.md)（接手必读：Pass 布局 / 常量偏移 / 根签名）、[docs/PERFORMANCE.md](PERFORMANCE.md)（M7 性能预算 / 显存 / 设备丢失演练）、**[docs/WORKSTREAMS.md](WORKSTREAMS.md)（M8+ 三条并行工作路线 A/B/C、接口契约与 GitHub 协作规范）**。

最后更新：2026-12-25 12:05（**路线 C（导航与界面）C-01~C-07 全部完成**：10:16 实机确认 `--demo-ui` 罗盘/面板/`M` 键海图，10:32 屏外目标边缘箭头，10:45 界面全中文化 + 中文点阵，10:50 海图收集/地标进度，11:18/11:41 实机截图确认中文游玩态与 2.66× 海图，11:22 修复罗盘负航向错档；**路线 B（玩法数据层）B-01~B-08 全部完成**：岛 ini 底座、MapBaker 海图、hero/boat 接口、StylePack、QuerySurface + 沙滩 spawn、交互物系统、多岛管线 island_02、13 项 `--verify-route` 校验工具；M7 性能收口待实机演练；**路线 A（角色/相机/驾船/多岛渲染）未开工**）

---

## 一、一句话现状

原生 **D3D12 + SM 6.x / DXC** 从零手写的程序化海岛 Demo，画风 = 二次元风格化（原神式 Cel 色阶 + 收敛高光）融合 **《风之杖 HD》**（卡通动态海水 + 圆润夸张道具比例）。**渲染里程碑 M0 ~ M5b 全部完成并实机确认**（HDR + SSAO + Bloom + ACES + TAA + 全屏深度/法线描边 + 地形细节法线 + 多尺度远海）。**M6（HUD 环境调参面板）经讨论取消并已回退**：后续按游戏做，场景固定、太阳/天空/雾/风/水参数写死，不做运行时环境调参；动态天气留到后续再议。**M7 性能收口代码与文档已完成**（`docs/PERFORMANCE.md`、HUD `VRAM` 读数、`F9` 设备丢失重建演练），待实机演练确认；此后进入玩法 M8~M13（只写进了计划 `PLAN.md` §9，**未开工**）。

**玩法线三条并行路线进度**：路线 C（导航界面）与路线 B（玩法数据层）已完成，路线 A（操控/相机/驾船/多岛渲染接线）未开工。
路线 B 交付物：岛 ini 数据底座（`assets/islands/island_NN.ini`）、MapBaker 海图（512² 底图 + 256² 迷雾）、hero/boat 拆分接口、StylePack 风格包（RampBaker 参数化，shrine 逐字节对齐）、QuerySurface 表面查询 + 干燥沙滩 spawn 标定、交互物系统（Light/Break/Push + 事件队列）、多岛管线原型（island_02 渔村岛）、全岛关卡校验工具（13 项 `--verify-route`）。离线验证通道：`StylizedIsland.exe --dump-world --island N --verify-route`（不建 GPU）。

## 二、怎么跑

```powershell
# 最省事：双击仓库根目录 一键启动StylizedIsland.bat（编译 Release 并启动，默认带 --demo-ui → 直接看到路线 C 导航叠层）
# 只想看 M7 基线（不带 --demo-ui）：命令行 一键启动StylizedIsland.bat /plain
# 只编译：一键启动StylizedIsland.bat /buildonly，或在 StylizedIsland 目录内
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Configuration Release
```

- 环境：Windows 10 2004+/11、VS 2022（MSVC v143, C++20）、Windows SDK 10.0.26100、支持 D3D12 FL 12_2 的显卡。**零第三方依赖**（不用 ImGui / DirectXTK / d3dx12 / D3D12MA；HUD 为自绘位图字体：内嵌 ASCII 5×7 点阵 + 运行时 GDI 宋体 12/16/24 px 中文点阵，界面文案集中在 `src/ui/UiText.h`）。
- 新增 `.cpp/.h/.hlsl` 必须登记进 `StylizedIsland.vcxproj`；着色器在 `shaders/`，编译后由 PostBuildEvent 同步到 `bin/shaders/`；道具数据在 `assets/props.siprop`（由 `tools/bake_props.py` 离线烘焙）。
- 实测机：RTX 3060 Laptop，1920×1080，Release：**TRI ≈ 311,600 / DC 98 / GPU ≈ 2.1~2.6 ms / CPU ≈ 4~7 ms / 显存估算 ≈ 150 MiB**（M7 实测；完整预算表见 `docs/PERFORMANCE.md`）。

### 当前按键（HUD 上有提示）

| 键 | 作用 |
|---|---|
| 右键拖动 / 左键拖动 / 滚轮 / WASD / Q E | 相机环绕 / 平移 / 推拉 / 平移 / 升降 |
| R | 重置相机（太阳/场景固定，不再有环境调参键） |
| F1 / V | 显隐调试面板（`--demo-ui` 下默认收起；展开时罗盘/横幅自动下移让位） / 垂直同步 |
| **O / B / N / T** | **描边 / Bloom / SSAO / TAA 开关（对比用）** |
| F9 | 设备丢失恢复演练：重建全部 GPU 资源（调试用，不显示在 HUD） |
| ESC | 退出（`--demo-ui` 下海图打开时先关图，再按才退出） |

> 太阳/时段/雾/风/水等环境参数在代码里固定（`Renderer::RecomputeSun` 与各着色器常量），运行时没有调参入口；HUD 只显示性能数据（含 `VRAM … MB` 显存读数）+ 相机操作与上述开关提示。启动参数 `--test-device-lost` 会在运行中自动重建 GPU 资源 3 次（演练用）。

### 路线 C 演示模式（`--demo-ui`，一键启动脚本默认开启）

```powershell
一键启动StylizedIsland.bat             # 双击/命令行：编译 Release + 带 --demo-ui 启动（新内容）
一键启动StylizedIsland.bat /plain      # 不带 --demo-ui，M7 基线画面（别名 /base /no-demo）
bin\StylizedIsland.exe --demo-ui       # 绕过脚本直接启动（假位姿/假事件驱动罗盘、提示、事件横幅、M 键海图）
```

| 键 | 作用 |
|---|---|
| M | 开 / 关实时海图（开图冻结相机与演示时钟；关图恢复） |
| 滚轮（图内） | 缩放 0.5 ~ 3.0× |
| 左键（图内） | 原地点击 = 放图钉（上限 8）；按住拖动 = 平移海图 |
| 右键（图内） | 删除光标 26 px 内最近的图钉（开图期间右键不再触发相机鼠标捕获） |
| 方向键（图内） | 平移海图 |
| ESC | 海图打开时先关图；关图后再按退出 |
| F1 | 展开 / 收起左上角调试面板（**默认收起**；叠层始终显示，面板展开时罗盘/横幅自动让到面板下方） |

> 不带 `--demo-ui` 时叠层完全不参与渲染，画面、按键与 M7 基线一致。`--demo-ui` 启动后左上角调试面板默认收起，画面为正常游戏状态（界面全中文）：**罗盘带贴屏幕顶部居中（top = 20·s）**，带下 `航向 xxx 西` 行、目标菱形 + `目标 xx 米` 标签、事件横幅在罗盘下方居中、`[E] 上船/点灯/…` 提示在屏中下。演示假数据：假岛半径 192 m / 地图 504 m、玩家绕岛心 68 m 圆环行走并揭示迷雾（半径 104 m）、6 个地标（1 个已发现）、假船/假目标、5 段 `[E]` 提示轮换、48 s 一轮 7 条事件横幅。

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

> 分支 `feat/c-01-navoverlay-shell`，截至 11:25 共 12 个提交（最新 `8184545`；尚未推远端，沙箱无外网）。叠层接入点已按 `WORKSTREAMS.md` 每帧调用顺序预留：A 填 `NavState` / `WorldEvent` 列表 → `NavOverlay::UpdateInput` → `NavOverlay::Build/Render`（HUD 末尾）；Esc 用 `Renderer::HandleBack()`、自由光标用 `Renderer::WantsFreeCursor()`。音效占位由 `Renderer::Frame` 4.1b 消费 `m_navEvents` + `mapOpen`/`onBoat` 跳变（A 只需照常把 `WorldEvent` 推进 `m_navEvents`）；演示脚本见 **`docs/DEMO_SCRIPT.md`**。

> 收集进度说明（给 A / B）：契约 `NavState` / `IslandMapData` 暂无 `collected` 字段，C-05 的「收集 n / 8」暂由 `Collected` 事件的 `param` 自计（`param` ≥ 1 视为收集后的总数，否则 +1；同岛单调不回退；`islandId` 变化或切岛清零；上限 8，对应 `UiText::BannerCollected` 的「收集 n / 8」）。若后续 A 在 `NavState` 追加 `collectedMask / collectedCount` 并按 RFC 冻结，C 只需把 `QueueEvents` 里的自计替换为读字段即可（显示层不变）。
>
> 界面上屏文案已全部中文化：调试面板/性能面板（含逐 Pass 中文名）、罗盘（方位字「北/东北/…」、`航向 236 西`、`目标 91 米`）、`[E] 上船/下船/点灯/击碎/推动`、事件横幅、海图标题/侧栏/图例/地标标签/指北「北」/比例尺「100 米」/操作提示。改文案只改 `src/ui/UiText.h`；新增汉字由 `UiText::Vocabulary()` 自动收集进图集（最多 468 字）；系统缺中文字体时启动 WARN 并降级 `?`。**给 A**：`ComposeHudData` 里现有文案已改走 `UiText::*`（排版未动）；A 新增行时请在 `UiText.h` 加条目并用 `UiText::*`（中文自动入图集），不要直接写英文/宽字符字面量。契约值（`promptKey` 等）仍为英文，显示层由 `PromptLabel()` 映射。
>
> 给 A 的 `viewYaw` 提醒：契约约定 `forward = (sin viewYaw, 0, cos viewYaw)`（视线方向），而 `Camera::Yaw()` 是**轨道角**（眼位方向 `(sin,cos)` 乘距离，`Camera::Forward()` 的朝向与之相反）——接真实相机时请传 `YawFromDir(cam.Forward().x, cam.Forward().z)`（即 `camYaw + π` 折回 `[-π,π]`），否则罗盘方位与屏外目标箭头会左右/前后颠倒。


## 三·三、路线 B（玩法数据层）进度 —— `docs/WORKSTREAMS.md` B-01~B-08（2026-12-25 完成）

**纯 CPU 数据层、不建 GPU**；离线 `--dump-world --island N --verify-route` 验证（两岛全 PASS）。

| Issue | 内容 | 状态 |
|---|---|---|
| B-01 | 世界数据底座（IniDoc / IslandDesc / WorldRuntime）+ `island_01.ini`（首岛硬编码 1:1 导出） | ✅ |
| B-02 | MapBaker 海图（512² RGBA 底图 + 256² 迷雾 + 地标图钉，R=陆掩码/G=等高线/B=高程/A=深浅） | ✅ |
| B-03 | hero/boat 拆分：`Props::Place(excludeBoat)` + `BoatMeshIndex/HeroMeshIndex()`；`bake_props.py` 新增 `build_hero()` 低模 Q 版角色（210 三角） | ✅ 接口（资产待重烘） |
| B-04 | StylePack 风格包（CelRamp/SkyPack/WaterPack/VegetationPack）+ `RampBaker::SetStyle()` 参数化，shrine 预设逐字节对齐现版 | ✅ |
| B-05 | `QuerySurface(x,z)` 表面查询（高度/水深/坡度/walkable/landing）+ 干燥沙滩 spawn 自动标定（首岛 (60.6,133.5)、岛 2 (-119.3,94.5)） | ✅ |
| B-06 | 交互物系统（Light/Break/Push + 状态机 Locked→Available→Done + WorldEvent 队列 + 登顶判定 + 存档点） | ✅ |
| B-07 | 多岛管线：`--island N` 开关、地形 seed 从 ini 读、`island_02.ini` 渔村岛原型（换 ini→换 seed→换地形，轮廓实测不同） | ✅ 原型 |
| B-08 | 全岛关卡校验工具（13 项 `--verify-route`：路线连通/交互物在陆地/地标不重叠）+ `docs/ASSETS.md` 岛屿数据改法文档 | ✅ |

> **给路线 A**：B 的全部接口在 `src/world/WorldRuntime.h` 与 `src/gameplay/GameContract.h`（main 版已冻结）；`InteractableSystem::NearestAvailable()` 返回最近交互物、`DrainEvents()` 取走事件队列、`CheckSummit()` 登顶判定、`LastSavePoint()` 存档点回退。
> **给路线 C**：`WorldRuntime::Map()` 直接返回 `IslandMapData`（底图 RGBA + 迷雾 + 32 图钉），与 C-04/C-05 已画好的海图叠层对接即可。
## 四、未完成（渲染/性能线 M0~M7 已收口，以下为玩法线 PLAN §9，均未开工）

| 项 | 内容 | 状态 |
|---|---|---|
| ~~M6~~ | ~~HUD 调参面板（太阳/时段/色板/Cel 阶数/雾/风/种子/后处理/水）~~ | ❌ 已取消并回退（09:18）：场景固定，不做运行时环境调参；动态天气后续再议 |
| M8 | 玩法骨架：角色胶囊体 + 风之杖 HD 式第三人称跟拍相机（环绕/推拉/回正/浪涌浮动）+ 输入层 + 地形行走碰撞 | ⬜ 路线 A |
| M9 | 航海：小船从静态道具变可驾驶实体（推进/舵/惯性/随浪姿态）、浅滩搁浅、靠岸上下船、航迹泡沫 | ⬜ 路线 A |
| M10 | 首座日式岛「海→山」通关关卡：山路/台阶/栈道/木桥连通、可交互障碍与解锁、登顶反馈 | ⬜ 路线 A+B（数据 B 已备） |
| M11 | 多岛与风格包：世界描述→多座岛程序化生成；≥3 种地域风格；远景 LOD | ⬜ 路线 A+B（岛 2 原型已通） |
| M12 | 地图与导航：罗盘 HUD、`M` 实时海图 | ✅ 路线 C（C-01~C-07 完成） |
| M13 | 内容与收口：难度曲线、收集物、音效/配乐占位、多岛性能复测、操作说明与演示脚本 | ⬜ 路线 A/C |

## 五、已知问题 / 当前局限（如实）

1. **M5b 已收尾**：23:08 四张复测确认两处回归（草/树被描黑、近景地形流纹）全部消失；首轮问题截图保留在 `docs/screenshots/M5b_review1_*.png` 作对照。后续若再调：描边灵敏度/强度、TAA 历史权重（0.90）与地形细节幅值（0.085/0.070）见 `WORKLOG.md`「M5b 可调参数速查」。
1b. **TAA 静止微抖（25 日修）**：TAA 的 16 相位 Halton 抖动在相机静止时仍逐帧循环，±0.5 px 的亚像素摆动看起来像“镜头在抖”。现在相位只在**相机运动**（未抖动 viewProj 与上一帧不同）时推进，静止即冻结，画面稳定；`T` 关掉 TAA 同样无抖动。
1c. **M6 已回退**：不提供运行时环境/画质调参面板（场景固定）；`1/2/3` 与方向键改太阳的功能一并移除，`R` 只复位相机。
1d. **M7 待实机演练**：`F9` / `--test-device-lost` 的设备重建路径只在本机编译通过，尚未实机跑过；VRAM 读数是进程本地段总量（含驱动开销），不是单资源精确值。实录后把数字回填 `docs/PERFORMANCE.md` §8。
1e. **路线 C 待实机复核**：`--demo-ui` 的罗盘/提示/横幅/海图只在离线预览（Python 整帧重放）里核对过布局与配色，**尚未在 GPU 上真机跑过**（沙箱起不了 D3D12 窗口）；已知取舍：迷雾重传走 `Uploader`（内部 `EndAndWait` 阻塞等 GPU），行进中按 0.2 s 节流、开图瞬间强制补传，代价是海图打开/迷雾变化时可能有一次性 ~1 ms 级提交抖动；调试面板与导航叠层已解耦：F1 只开关左上角调试面板（`--demo-ui` 下默认收起，罗盘因此可贴顶居中），叠层始终显示；演示假数据源与正式数据源的接线（A 的 `GameSession`）尚未联调；中文点阵走的是 GDI 光栅化 + 1024² R8 图集，离线镜像已验证布局，GPU 上实际渲染（宋体点阵清晰度、`F1` 面板宽度、海图侧栏宽度）待实机复测确认（`island.log` 应出现「中文点阵就绪: N 个汉字 × 3 档」）；海图缩放 / 放钉 / 删钉 / 方向键平移 / 切岛重置 / `F9` 重建只能实机确认（逻辑已按代码走查：滚轮每格 ×1.15 钳制 0.5~3×、拖动 6 px 阈值、删钉命中 26 px、平移钳制 ±`span·(1−1/zoom)/2`、8 钉上限）。
2. 相机只有**轨道展示相机**（绕岛心旋转/推拉），没有角色、没有操控、没有手柄。
3. 小船是**静态道具**（仅在着色器里随波横摇/纵摇、随风向微摆），不能驾驶；`waterFx` 只有单个船位泡沫环。
4. **单岛单风格**（日式神社岛），没有多岛加载、没有海图/罗盘、没有存档/目标/收集。
5. 远海 / 掠射角 / 草簇 / 细高光已由 M5a 多尺度涌浪 + M5b TAA 与全屏描边处理；**地形细节法线在默认 400 m 机位基本看不见**（按像素足迹淡出，拉近才出现），这是设计如此。
6. 没有音频、没有本地化/菜单界面、没有设置界面；**没有运行时环境调参/动态天气**（M6 已取消，场景与光照固定，只有 O/B/N/T 四个对比开关）。
7. 俯视 86° 这类极端检查角不是游戏视角，只做了对比度压低，不做完整适配。
8. 性能数据只在 RTX 3060 Laptop / 1920×1080 / Release 下测过；其他显卡未测。

## 六、给组员的上手建议

- 先看本文件 → 再翻 `README.md` 的截图和 §6 实测数据 → 要改代码前必读 `docs/COLLABORATION.md`（Pass 布局、`PerFrameConstants` 偏移与双端 `static_assert`、根签名、PostPass 的 9 张 RT 与描述符表）。
- 改水面：只动 `shaders/Water.hlsl`，先跑离线预览脚本（`%TEMP%\si_farwater_sim.py`）再实机；`docs/WORKLOG.md`「M5a 远景海面复核」有可调参数速查。**不要**用 `line` 当变量名（HLSL 保留字），**不要**把远处噪声白浪的阈值边宽按足迹放宽（会成大块浅色糊斑），**不要**用波高等值线画白沫（会闭合成长圆环）。
- 改渲染常量：`src/render/FrameConstants.h` 与 `src/scene/SharedTypes.h` 两端必须同步（有 `static_assert` 校验 offset/size）。
- 新增着色器入口：先用 DXC 离线校验（`vs_6_5 / ps_6_5` 与 `6_0` 各一遍），再编译 Release。
