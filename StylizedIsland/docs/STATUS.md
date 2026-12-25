# 项目进度交接（StylizedIsland / 风之屿）

> 给组员看的速览：现在做到哪、哪些已完成、哪些没做、怎么跑起来、已知问题。
> 详细内容见 [README.md](../README.md)（总览与实机数据）、[docs/PLAN.md](PLAN.md)（技术方案 + §9 玩法路线）、[docs/WORKLOG.md](WORKLOG.md)（逐轮记录与踩坑）、[docs/COLLABORATION.md](COLLABORATION.md)（接手必读：Pass 布局 / 常量偏移 / 根签名）、[docs/PERFORMANCE.md](PERFORMANCE.md)（M7 性能预算 / 显存 / 设备丢失演练）、**[docs/WORKSTREAMS.md](WORKSTREAMS.md)（M8+ 三条并行工作路线 A/B/C、接口契约与 GitHub 协作规范）**。

最后更新：2026-12-25 11:50（**路线 B（玩法数据层 B-01~B-08）全部交付完毕**；M7 性能收口待实机演练；路线 A/C 未开工）

---

## 一、一句话现状

原生 **D3D12 + SM 6.x / DXC** 从零手写的程序化海岛 Demo，画风 = 二次元风格化（原神式 Cel 色阶 + 收敛高光）融合 **《风之杖 HD》**（卡通动态海水 + 圆润夸张道具比例）。**渲染里程碑 M0 ~ M5b 全部完成并实机确认**（HDR + SSAO + Bloom + ACES + TAA + 全屏深度/法线描边 + 地形细节法线 + 多尺度远海）。**M6（HUD 环境调参面板）经讨论取消并已回退**：后续按游戏做，场景固定、太阳/天空/雾/风/水参数写死，不做运行时环境调参；动态天气留到后续再议。**M7 性能收口代码与文档已完成**（`docs/PERFORMANCE.md`、HUD `VRAM` 读数、`F9` 设备丢失重建演练），待实机演练确认。

**玩法线已拆为三条并行路线（见 `WORKSTREAMS.md`），路线 B（玩法数据层）已全部交付（B-01~B-08）**：岛 ini 数据底座、MapBaker 海图（512² 底图 + 256² 迷雾）、hero/boat 拆分接口、StylePack 风格包、QuerySurface 表面查询 + 干燥沙滩 spawn 标定、交互物系统（Light/Break/Push + 事件队列）、多岛管线（island_02 原型）、全岛关卡校验工具（13 项 `--verify-route`）。数据均在 `assets/islands/island_NN.ini`，离线验证通道 `StylizedIsland.exe --dump-world --island N --verify-route`（不建 GPU）。**路线 A（角色/相机/驾船/多岛渲染）与路线 C（罗盘/海图 UI）尚未开工**。

## 二、怎么跑

```powershell
# 最省事：双击仓库根目录 一键启动StylizedIsland.bat（编译 Release 并启动）
# 只编译：StylizedIsland 目录内
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Configuration Release
```

- 环境：Windows 10 2004+/11、VS 2022（MSVC v143, C++20）、Windows SDK 10.0.26100、支持 D3D12 FL 12_2 的显卡。**零第三方依赖**（不用 ImGui / DirectXTK / d3dx12 / D3D12MA；HUD 是 5×7 点阵自绘）。
- 新增 `.cpp/.h/.hlsl` 必须登记进 `StylizedIsland.vcxproj`；着色器在 `shaders/`，编译后由 PostBuildEvent 同步到 `bin/shaders/`；道具数据在 `assets/props.siprop`（由 `tools/bake_props.py` 离线烘焙）。
- 实测机：RTX 3060 Laptop，1920×1080，Release：**TRI ≈ 311,600 / DC 98 / GPU ≈ 2.1~2.6 ms / CPU ≈ 4~7 ms / 显存估算 ≈ 150 MiB**（M7 实测；完整预算表见 `docs/PERFORMANCE.md`）。

### 当前按键（HUD 上有提示）

| 键 | 作用 |
|---|---|
| 右键拖动 / 左键拖动 / 滚轮 / WASD / Q E | 相机环绕 / 平移 / 推拉 / 平移 / 升降 |
| R | 重置相机（太阳/场景固定，不再有环境调参键） |
| F1 / V | 显隐 HUD / 垂直同步 |
| **O / B / N / T** | **描边 / Bloom / SSAO / TAA 开关（对比用）** |
| F9 | 设备丢失恢复演练：重建全部 GPU 资源（调试用，不显示在 HUD） |
| ESC | 退出 |

> 太阳/时段/雾/风/水等环境参数在代码里固定（`Renderer::RecomputeSun` 与各着色器常量），运行时没有调参入口；HUD 只显示性能数据（含 `VRAM … MB` 显存读数）+ 相机操作与上述开关提示。启动参数 `--test-device-lost` 会在运行中自动重建 GPU 资源 3 次（演练用）。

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

## 四、已完成（玩法数据层 / 路线 B）与未完成（玩法线）

**路线 B（数据层，全部完成 2026-12-25）**——纯 CPU、不建 GPU，离线 `--dump-world --island N --verify-route` 验证：

| Issue | 内容 | 状态 |
|---|---|---|
| B-01 | 世界数据底座（IniDoc / IslandDesc / WorldRuntime）+ island_01.ini | ✅ |
| B-02 | MapBaker 海图（512² 底图 + 256² 迷雾 + 地标图钉） | ✅ |
| B-03 | hero/boat 拆分（C++ 接口 + bake_props.py hero 生成器；资产待重烘） | ✅ 接口 |
| B-04 | StylePack 风格包 + RampBaker 参数化（shrine 逐字节对齐） | ✅ |
| B-05 | QuerySurface 表面查询 + 干燥沙滩 spawn 标定 | ✅ |
| B-06 | 交互物系统（Light/Break/Push + Locked→Available→Done + 事件队列） | ✅ |
| B-07 | 多岛管线（island_02 渔村岛原型，换 ini→换 seed→换地形） | ✅ 原型 |
| B-08 | 全岛关卡校验工具（13 项 `--verify-route`）+ ASSETS.md 文档 | ✅ |

**未完成（玩法线，均待路线 A/C 开工）**：

| 项 | 内容 | 状态 |
|---|---|---|
| ~~M6~~ | ~~HUD 调参面板（太阳/时段/色板/Cel 阶数/雾/风/种子/后处理/水）~~ | ❌ 已取消并回退（09:18）：场景固定，不做运行时环境调参；动态天气后续再议 |
| M8 | 玩法骨架：角色胶囊体 + 风之杖 HD 式第三人称跟拍相机（环绕 / 推拉 / 回正 / 浪涌浮动）+ 输入层 + 地形行走碰撞 | ⬜ 路线 A |
| M9 | 航海：小船从静态道具变可驾驶实体（推进/舵/惯性/随浪姿态）、浅滩搁浅、靠岸上下船、航迹泡沫（`waterFx` 扩成环形缓冲） | ⬜ 路线 A |
| M10 | 首座日式岛「海 → 山」通关关卡：山路/台阶/栈道/木桥连通、可交互障碍与解锁、登顶反馈（环绕镜头 + 光柱 + 地图点亮） | ⬜ 路线 A+B（数据 B 已备） |
| M11 | 多岛与风格包：世界描述 → 多座岛程序化生成；≥3 种地域风格（热带渔村 / 雪国 / 火山 / 沙漠遗迹 / 灯塔岛…）；远景 LOD | ⬜ 路线 A+B（岛 2 原型已通） |
| M12 | 地图与导航：罗盘 HUD、`M` 实时海图（轮廓/等深线、船位朝向、地标、未探明迷雾、图钉） | ⬜ 路线 C（消费 B 的 IslandMapData） |
| M13 | 内容与收口：难度曲线、收集物、音效/配乐占位、多岛性能复测、操作说明与演示脚本 | ⬜ 路线 A/C |

## 五、已知问题 / 当前局限（如实）

1. **M5b 已收尾**：23:08 四张复测确认两处回归（草/树被描黑、近景地形流纹）全部消失；首轮问题截图保留在 `docs/screenshots/M5b_review1_*.png` 作对照。后续若再调：描边灵敏度/强度、TAA 历史权重（0.90）与地形细节幅值（0.085/0.070）见 `WORKLOG.md`「M5b 可调参数速查」。
1b. **TAA 静止微抖（25 日修）**：TAA 的 16 相位 Halton 抖动在相机静止时仍逐帧循环，±0.5 px 的亚像素摆动看起来像“镜头在抖”。现在相位只在**相机运动**（未抖动 viewProj 与上一帧不同）时推进，静止即冻结，画面稳定；`T` 关掉 TAA 同样无抖动。
1c. **M6 已回退**：不提供运行时环境/画质调参面板（场景固定）；`1/2/3` 与方向键改太阳的功能一并移除，`R` 只复位相机。
1d. **M7 待实机演练**：`F9` / `--test-device-lost` 的设备重建路径只在本机编译通过，尚未实机跑过；VRAM 读数是进程本地段总量（含驱动开销），不是单资源精确值。实录后把数字回填 `docs/PERFORMANCE.md` §8。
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
