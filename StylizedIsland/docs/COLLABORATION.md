# 协作指南（COLLABORATION）

> 面向**接手或参与开发**的同学：这份文档告诉你环境怎么配、代码怎么放、加一个新功能要动哪些文件、
> 以及怎么验证"真的能跑"。技术方案见 [PLAN.md](PLAN.md)，历史踩坑见 [WORKLOG.md](WORKLOG.md)。

---

## 0. 三分钟上手

```powershell
cd StylizedIsland
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Configuration Release   # 编译
powershell -ExecutionPolicy Bypass -File .\run.ps1                            # 启动
```

也可以直接双击仓库根目录的 `一键启动StylizedIsland.bat`（= 编译 Release + 启动；默认带 `--demo-ui` 开路线 C 导航叠层，`/plain` 走 M7 基线不带叠层，`/buildonly` 只编译，`/help` 看选项）。
注意该 bat 的内容必须保持纯 ASCII（cmd.exe 会按 ANSI 解析 UTF-8 中文导致命令错位）。

启动后按 `F1` 开关左上角调试面板（`--demo-ui` 下默认收起，走正常游戏画面），面板里能看到 FPS、逐 Pass GPU 耗时、真实三角数与 DrawCall；导航叠层（罗盘/提示/横幅/海图）不受 F1 影响。
日志在进程启动目录的 `island.log`（一键启动脚本下是 `StylizedIsland\island.log`，直接双击 bin 里的 exe 时是 `bin\island.log`；共享打开，运行中可读）。**任何改动都必须编译通过并至少跑一次截图，同时更新根目录 `README.md` §1「当前状态」表与文首「最后更新」行（见 §7 自检清单）。**

---

## 1. 环境与工具链（重要，先读这一节能省两小时）

| 事项 | 结论 |
|---|---|
| 构建入口 | 两套：`CMakeLists.txt`（有 cmake 时）与 `StylizedIsland.vcxproj`（本机唯一的验证通道） |
| **新增源文件** | `.cpp/.h` 必须**同时**加进 `StylizedIsland.vcxproj` 的 `ItemGroup`；CMake 用 GLOB 自动收 |
| 着色器 | **运行时用 DXC 编译**（`src/core/ShaderCompiler.cpp`），改 `.hlsl` 不用重编 C++，但必须同步到 `bin\shaders\`（build.ps1 / 后期生成事件会自动拷） |
| DXC 依赖 | 链接 `dxcompiler.lib`；`build.ps1` 会把 SDK 的 `dxcompiler.dll` / `dxil.dll` 拷到 `bin\` |
| 本机 SDK 命名 | SDK 10.0.26100 的枚举是 `D3D_FEATURE_LEVEL_12_2`、`D3D_SHADER_MODEL_6_6`（**没有** `D3D12_` 前缀），别改回书上的写法 |
| 新 Pass 着色器 `CreateGraphicsPipelineState` 返回 `0x80070057 E_INVALIDARG` | 多半是把 profile 硬编码成了 `vs_6_6`/`ps_6_6`，而设备最高 SM 只有 6.5（如 RTX 3060 Laptop）→ DXIL 版本高于设备支持。统一用 `compiler.VsProfile()` / `compiler.PsProfile()`（来自 `Device::VsProfile()/PsProfile()`，会随设备能力取 `6_0`~`6_6`）；`ShaderCompiler::Compile` 也会自动把 `vs_*`/`ps_*` 对齐到设备 profile |
| 调试层 | 本机无 `d3d12SDKLayers.dll`，代码里是容错降级（日志 WARN），不要当成 bug |
| 数学库 | 只用系统自带 `DirectXMath`（视为系统库），不引第三方 |
| 禁止 | DirectXTK / ImGui / d3dx12.h / D3D12MA / 任何 NuGet 包 / 下载外部模型贴图 |

---

## 2. 模块边界（改代码前先确认该放哪）

```
core  ←─ render ←─ passes
 ↑        ↑
 └────── scene（只产出几何/材质数据，不碰 GPU 状态）
```

| 目录 | 职责 | 允许依赖 |
|---|---|---|
| `src/core/` | 设备、队列、交换链、描述符堆、帧资源/上传竞技场、根签名、PSO 缓存、着色器编译器、日志、窗口、输入 | 只依赖 D3D12/Win32 |
| `src/render/` | `Renderer` 负责 Pass 编排与设备丢失重建；`GpuProfiler` 计时；`FrameConstants.h` 每帧常量 | `core` |
| `src/passes/` | 每个 Pass 自己的根签名 + PSO + Render 函数 | `core`、`render`、`scene` 的数据结构 |
| `src/scene/` | `Camera`、`Terrain`、`Vegetation`（CPU 生成 + GPU 上传）、`Props`（读 `assets/props.siprop`、按地形摆放实例、生成接触阴影网格、上传 GPU）等场景数据 | `core`（上传用） |
| `src/ui/` | 位图字体（ASCII 5×7 + 中文点阵 1024² R8 图集）、HUD、导航叠层 `NavOverlay`、界面文案表 `UiText.h`（正交像素坐标） | `core` |
| `shaders/` | 每个 Pass 一个 `.hlsl`，公共部分在 `common/` | — |

**硬规则**：`core` 里不出现 `scene/passes` 的 include；`scene` 不直接创建 PSO；所有 GPU 状态只在 `passes` / `render` 里设置。

---

## 3. 代码风格

- 命名空间统一 `si`；文件名 = 类名（`ShadowPass.h/.cpp`）；私有成员 `m_camelCase`；常量 `kPascalCase`。
- C++20，禁止裸 `new/delete`，GPU 对象一律 `ComPtr`。
- **错误处理**：所有 HRESULT 走 `SI_CHECK(hr, "中文说明")`；设备丢失会自动抛 `DeviceLostError` 由主循环重建，不要把这类错误吞掉。
- 注释写**中文**、解释"为什么"而不是"是什么"；不写无信息量的注释。
- 不要为了一个临时需求加抽象层：需要第二个调用者时再抽。

---

## 4. 新增一个渲染 Pass 的标准流程

以"水面 Pass"为例，按顺序做，缺一步就会崩或画不出：

1. **写蓝图**：确定输入（要哪些 SRV/CB）、输出（RT/DSV/UAV）、是否写深度、是否要 Stencil。
2. `shaders/Water.hlsl`：入口函数命名统一 `VSMain` / `PSMain`；公共代码放 `shaders/common/`。
3. `src/passes/WaterPass.h/.cpp`：
   - `Create(device, compiler, rtvFormat, ...)`：建根签名 + 编译着色器 + 建 PSO；
   - `Render(list, frameConstants, rtv, dsv, ...)`：`OMSetRenderTargets` → `RSSetViewports/ScissorRects` → `SetDescriptorHeaps`
     → `SetPipelineState` → `SetGraphicsRootSignature` → 绑根参数 → `IASet*` → `Draw*`；
   - `Destroy()`：释放全部 ComPtr（**设备丢失时会重新 Create，Destroy 必须干净**）。
4. **根签名**：用 `RootSignatureBuilder`（`AddRootCbv` / `AddRootConstants` / `AddSrvTable` / `AddRootSrv` / `AddStaticSampler`）；
   不要手写 `D3D12_ROOT_SIGNATURE_DESC` 序列化。`AddRootSrv(reg, visibility)` 是**无描述符**的缓冲直绑
   （主角逐帧动画表 `t3` 用的就是它：`SetGraphicsRootShaderResourceView(idx, props.HeroAnimGpuAddress())`），
   适合「一个结构化缓冲、每 Pass 只换地址」的场景；占 1 个根参数槽，比描述符表少一次堆间接寻址。
5. **描述符**：shader-visible SRV 统一从 `Renderer::m_srvHeap` 线性分配（`Allocate(n)`），
   连续描述的 SRV 才能放进同一张表；分配顺序在 `Renderer::CreateSceneResources()` 里集中管理。
6. **接线 `Renderer::Frame`**：用 `m_profiler.BeginPass(list, frameIndex, slot, "WATER")` / `EndPass` 包住，
   slot 编号全局唯一（**当前 14 个，2026-12-28 实况**：`0 SHADOW / 1 SKY / 2 TERRAIN / 3 PROP / 4 DEBRIS / 5 OUTLINE / 6 VEG / 7 WATER / 8 CLOUD / 9 TAA / 10 SSAO / 11 BLOOM / 12 POST / 13 HUD`；`DEBRIS`（碎石/拾取闪屑粒子）插在道具之后、全屏描边之前，OUTLINE~HUD 因此顺延一位；**收集物 `CollectiblePass` 不占新槽**，与道具同用槽 3「PROP」，HUD 分项也不新增行。新 Pass 插在中间要顺延后面的编号，并同步 `UiText::PassLabel` 与 HUD 分项）。
   注意资源屏障：`RENDER_TARGET` ↔ `PIXEL_SHADER_RESOURCE` 成对切换；
   **M5 起场景 Pass（SKY..CLOUD）全部输出到 `PostPass` 持有的 HDR 场景目标（RGBA16F，`PostPass::SceneRtv()`），不再直接画后台缓冲**；
   `PostPass` 自己跟踪场景色 / SSAO / Bloom 各 RT 的状态（`Transition`），`Renderer` 只需在 CLOUD 之后把主深度切到 `PIXEL_SHADER_RESOURCE`、在 POST 之后切回 `DEPTH_WRITE`，并在 POST 末尾调用 `m_postPass.RestoreTargets(list)`；HUD 画在色调映射后的后台缓冲上。M5b 起 `PostPass` 自管两步：OUTLINE 在 **PROP 之后、VEG 之前**用 alpha 混合直接写场景 RT（此刻深度为 PSR，且缓冲里只有地形 + 道具，草/树不在深度里，所以不会被描黑边；植被/水面/云随后绘制会自然盖住其背后的墨线）；TAA 在 CLOUD 之后把场景 RT 切到 PSR，读写历史乒乓并翻转 `m_taaRead`。**不要把 OUTLINE 挪到 VEG 之后**，否则 1~2 px 草叶会整株被判成深度边并描成墨色。
   主深度在 TERRAIN 之后是 `DEPTH_WRITE`；VEG（M3）与 PROP（M4）接在 TERRAIN 之后、与地形共用同一 DSV/深度缓冲且**不清理深度**；
   WATER 读深度前切到 `PIXEL_SHADER_RESOURCE`，WATER 之后切回 `DEPTH_WRITE`
   （CLOUD 要 depth test，下一帧 TERRAIN 要清深度）。**同一深度资源不能同时绑 DSV 和做 SRV**：WATER 的 PSO 不绑 DSV，
   遮挡在着色器里用深度重建世界点自行判断。**新增 Pass 记得同步 HUD 的 DC 计数公式**（`Renderer::ComposeHudData`：`postDc = 11 + (描边开 ? 1 : 0)` = 描边 + TAA + SSAO 2 + Bloom 7 + 合成；含草不投影、描边可关的扣减）。
7. **设备丢失**：把新 Pass 加进 `CreateSceneResources()` 与 `DestroySceneResources()`；CPU 侧只需要的（如地形数据）留在对象里不要重建。
8. **Resize**：如果创建了与分辨率相关的 RT/DSV，放进 `CreateDepthTarget()` 同级的重建路径。
9. **HUD**：需要暴露的参数在 `Renderer::ComposeHudData` 里加一行（ASCII，短）。
10. **验证**：Release 编译 → 启动截图 → 看 HUD 的 Pass 耗时与 TRI/DC 是否合理。

---

## 5. 每帧常量与着色器约定

`shaders/common/SharedTypes.h` 与 `src/render/FrameConstants.h` 是**同一份结构的两面**，
字段顺序、偏移必须严格一致（C++ 侧有 `static_assert(sizeof==704)` 把关；M4.5 新增 `waterFx` 在偏移 496，M5 新增 `postParams` 在偏移 512，M5b 新增 `prevViewProj` 在 528、`taaParams` 在 592、`taaParams2` 在 608，V-27 新增 `shadowParams2` 在 624，P1.5 新增 `heroAnim0` 在 640、`heroAnim1` 在 656，**P4 V-28 新增 `pointLightPosRadius` 在 672、`pointLightColorIntensity` 在 688 → 总长 704 B**）。
`waterFx` = 小帆船世界 XZ、泡沫环半径（米）、强度（0=关），由 `Renderer::Frame` 从 `Props` 的 boat 实例填入，供 `Water.hlsl` 画船周围泡沫环。
`pointLightPosRadius` = 石灯点光的 `xyz` 世界位置（灯室中心）+ `w` 影响半径（米）；`pointLightColorIntensity` = `rgb` 暖色 + `a` 强度（**0 = 关闭**，石灯未点亮时就是 0，`StylizedLighting.hlsl` 的 `LanternFill` 整段跳过）。它只做**加性环境染色**（不查 Ramp 色阶、不另算阴影），所以不会切碎已有的硬边色阶；`StylizedShade` 因此多一个 `worldPos` 参数（第 4 个），自发光网格可用最后一个可选参数 `pointFill = 0` 退出补光。
`postParams` = `(Bloom 强度, 曝光, SSAO 强度, SSAO 半径倍率)`，由 `Renderer::Frame` 填；把 Bloom / SSAO 强度置 0 即可关闭对应效果（后处理链路照常跑，方便 A/B 对比，`B` / `N` 键切换）。`taaParams` = `(历史权重 0.90, 上一帧历史可用, 当前抖动 NDC x/y)`、`taaParams2` = `(上一帧抖动 NDC x/y, TAA 开关, 0)`、`prevViewProj` = 上一帧**未抖动** viewProj；`T` 键开关 TAA（关闭时抖动为 0、下一帧 `taaReset` 丢弃历史）。改动步骤：

1. 改 `SharedTypes.h` 的 `PerFrameConstants`；
2. 改 `FrameConstants.h` 同步字段，并更新 `offsetof` / `sizeof` 断言；
3. 在 `Renderer::Frame` 里填值（每帧写进该帧的上传竞技场，**不要重建资源**）。

其它约定：

- 矩阵一律 **`row_major`**，着色器里用 `mul(rowVector, matrix)`，与 DirectXMath 行向量约定一致。
- 绑定槽位（沿用至今，别随意改）：
  | 槽 | 内容 |
  |---|---|
  | `b0` | `PerFrameConstants`（根 CBV） |
  | `t0..t3` | 连续 4 张 SRV：splat / Ramp LUT / CSM 阴影数组 / 主深度（R32_FLOAT，水面专用） |
  | `s0` | 线性 Wrap（albedo/splat） |
  | `s1` | 比较采样器（`COMPARISON_MIN_MAG_LINEAR_MIP_POINT` + `LESS_EQUAL`，阴影专用） |
  | `s3` | 点采样 Clamp（Ramp 色阶，保证阶跃干净） |
  说明：TerrainPass 的根签名描述符表只声明 3 张（t0..t2），VegetationPass（M3）与 PropPass（M4）用同构根签名并**直接复用 TerrainPass 的表**（只用 t1 ramp 与 t2 shadow，t0 不采样），WaterPass 声明 4 张（t0..t3），四者共用 `m_srvTableBase` 起始的同一段连续描述符。
- 道具（M4，`PropPass.cpp` ↔ `shaders/Prop.hlsl` ↔ `scene/Props.h`）：
  - 顶点槽 0 = `PropVertex`（48 B：POSITION / NORMAL / COLOR(rgb=albedo×AO, a=Ramp 行 0) / TEXCOORD(roughness, emissive)，即 `assets/props.siprop` 的顶点）；槽 1 = `PropInstance`（48 B，`PER_INSTANCE_DATA`，stepRate=1：INSTPOS / INSTYAW / INSTSCALE / INSTBOB / INSTSWAY / INSTTINT / INSTOUTLINE，偏移 0/12/16/20/24/28/32）。
  - 同一个根签名挂 **7 个 PSO**：主通道（CULL_NONE、写深度、`VSMain/PSMain`）、**主角主通道**（`VSMainHero/PSMain`）、描边（CULL_FRONT、`DepthWriteMask ZERO`、`VSOutline/PSOutline`，外扩 `0.022 m × instOutline × scale`）、**主角描边**（`VSOutlineHero/PSOutline`，用烘焙的逐帧平滑法线 `snrm` 外扩）、接触阴影（alpha 混合 `SRC_ALPHA/INV_SRC_ALPHA`、不写深度、输入 `ContactVertex` 28 B：POSITION / TEXCOORD0(uv) / TEXCOORD1(strength)）、以及阴影通道（独立根签名 = 16 个根常量 `b0` + **8 个根常量 `b1` = heroAnim0/1** + **根 SRV `t3` = 主角动画表**，两个入口：`ShadowDepth.hlsl::VSMainInstanced`（只读 INSTPOS/INSTYAW/INSTSCALE）与 `VSMainHero`）。
  - **P1.5 教训（别踩）**：`Prop.hlsl` 的 `VSInput` / `VSMain` / `VSOutline` 被 **`CollectiblePass` 复用**（收集物沿用同一套 Ramp/Cel/描边）。给 `VSInput` 加字段（例如动画标记）会让 `CollectiblePass` 的旧输入布局对不上，**启动时 `CreateGraphicsPipelineState(Collectible)` 直接 `E_INVALIDARG` 退出**。需要给道具加新顶点语义时的正确做法：**另开一套入口 + 入口自己的结构体 + 自己的 PSO**（主角就是这么做的：`HeroVSInput` / `VSMainHero` / `VSOutlineHero`），共享入口一行不动。
  - 主角动画表走**根 SRV（`t3`，无描述符）**：`Props::HeroAnimGpuAddress()` 为空时绑 0 也合法（静态道具的着色器分支不读它）。`props.Mesh(i).heroAnim == true` 的网格才用 Hero PSO。
  - `Render` 顺序：接触阴影 1 次 `DrawIndexedInstanced` → 道具主体（每个有实例的网格 1 次，主角换 Hero PSO）→ 描边（只画 `Mesh(i).outlineUsed` 的网格，可由 `O` 键关闭）。`RenderShadow` 对全部有实例的网格实例化绘制（按 `heroAnim` 选 PSO），由 `ShadowPass::Render` 在每级级联调用。
  - 新增道具只需改 `tools/bake_props.py` 的 `PROPS` 清单重新烘焙 + 在 `Props::Place` 里加摆放规则，**不用动 Pass**。
  - `Prop.hlsl` 的 `PropLocalMotion()`（船随波 + 梢部风摆）被主体与描边共用——改幅度/频率只改这一处；`PropRotateY()` 同理。
  - 摆放缩放基准：`Props.cpp::Place` 里 `kS = 1.5f` 是比例基准（各道具在 1.35~1.68 之间取值），摆位偏移与 `anchors` 半径都乘了 `kS`，放大/缩小整套道具时一起改。
- 海水（M4.5 起，`Water.hlsl`，全屏解析平面）：读 `t1` Ramp 行 1、`t3` 主深度、`gFrame.waterFx`。动态元素都在片元里：`SwellField(p,t,footWorld)`（**近/中/远三组**顺风方向波，按像素足迹 `w = 1 - smoothstep(0.09,0.30,foot·k)` 逐级交棒 → Cel 色带 0.94~1.08 + 波峰偏青 + 亮青边）、`VoronoiEdge()`（`cell = 34 m` 域扭曲格网 → 白沫线 + 深蓝暗环，`latticeFade` 120~340 m 近景点缀，`cov` 0.25~0.60 保持线条连续）、近/中两层 `WindStreak()` 顺风白浪（沿 `(0.86,0.50)` 拉长，`w = 0.022 + 0.30*foot*fv`，`fade` 0.055~0.14）+ 远海**波峰白冠线** `crestLine`（`|swellN-0.78|` 等值线，宽 `fwidth(swellN)*1.4`）× `breakup`、岸线同心环（`lapPhase`）、船泡沫环（`wfx`）；反射 `lerp(base*1.18, skyRefl, 0.34)` 保留海水本色，`WaterFog` 用 1.15 指数混向偏蓝 `seaHaze`。**教训**：不要把远处噪声白浪的阈值边宽按足迹放宽（值噪声梯度小 → 大片浅色糊斑），远海白沫用等值线细线 + 足迹淡出。**不要**把 `line` 当变量名（HLSL 保留字）。改完先用 `python` 按同一公式出预览（`%TEMP%\si_farwater_sim.py` 为默认机位整帧重放）再实机确认。
- 后处理（M5 / M5b，`PostPass.cpp` ↔ `shaders/Post.hlsl` ↔ `Renderer::Frame` Pass 5 + 9~12（DEBRIS 插入后整体顺延一位；加 DEBRIS 之前为 Pass 4 + 8~11））：
  - `PostPass` 持有 9 张自管 RT（`kTargetCount`，SRV 从 `m_srvBase` 起连续 9 张，RTV 在自建 `m_rtvHeap`）：0 场景 HDR（RGBA16F，全分辨率）、1 SSAO 原始（R8_UNORM，半分辨率）、2 SSAO 模糊（R8_UNORM，半分辨率）、3..6 Bloom 4 级（RGBA16F，1/2、1/4、1/8、1/16）、7/8 **TAA 历史乒乓**（RGBA16F，全分辨率；`rgb` = 结果色，`a` = 归一化视深 `curW/2400`，天空/开阔海面记 0）。`ResolvedSrvIndex()` = 7 + `m_taaRead` 是 TAA 后的最新结果，Bloom 与合成读它。
  - 一个根签名挂 8 个 PSO：`PSOutline`（alpha 混合 SRC_ALPHA/INV_SRC_ALPHA，直接盖到场景 RT）、`PSTaa`、`PSSsao`、`PSSsaoBlur`、`PSBloomPrefilter`、`PSBloomDown`、`PSBloomUp`（加法混合 ONE/ONE）、`PSTonemap`（输出后台缓冲格式）；顶点统一用 `VSFullscreen`（`SV_VertexID` 全屏三角形）。
  - **描边 `PSOutline`**（t0 = 主深度，**Pass 5，在 DEBRIS 与 VEG 之间**）：深度重建世界点/视深/中心差分法线 → Roberts Cross 深度边（相对视深差 0.035~0.10）+ 法线折痕边（0.35~0.80，仅 80~240 m 内）；中心无几何或 `worldPos.y < 0.02` 直接 `discard`（避免地形网格边界在水里画出假线、海床线透出水面）；强度 0.85 由 `O` 键控制（同时控制几何描边壳），关掉时不发起 draw。因为它跑在植被之前，深度里没有草/树，细草叶与树冠不会被描边（首轮实机踩坑记录见 WORKLOG「M5b 首轮实机复核」）。
  - **TAA `PSTaa`**（t0 = 场景 HDR，t1 = 上一帧历史，t2 = 主深度）：当前帧投影带 Halton(2,3) ±0.5 px 抖动（`Camera::SetJitter` 改投影 Z 行）；由深度重建世界点 → `prevViewProj`（未抖动）重投影 + `prevJitterUV` → 3×3 邻域 AABB clamp → 视深差 >4% / 越界 / `taaReset` 丢弃历史 → 位移 >24 px 时历史权重 0.9→0.5。**相位跟随相机**：`Renderer::Frame` 每帧比较未抖动 `viewProjNoJitter` 与 `m_prevViewProj`，只有相机移动时才推进 `m_taaPhase`（0..15），相机静止则冻结相位——否则静止画面逐帧 ±0.5 px 摆动会像“镜头在抖”（2026-12-25 修，见 WORKLOG「M6 取消 + TAA 静止微抖修复」）。**注意**：所有用 `gFrame.viewProj` 投影到屏幕的采样式 Pass（SSAO）与 `invViewProj` 反投影的 Pass（Sky/Water/TAA）都自动跟抖动一致；HUD 在色调映射之后，不受抖动影响。`Camera::ViewProjNoJitter()` 只给 `prevViewProj` 与相位判断用。
  - 根签名：`b0` 每帧常量（根 CBV）、`b1` 每 Pass 参数（4 个根常量，`SetGraphicsRoot32BitConstants`）、`t0`/`t1`/`t2` **三张各 1 个描述符的独立表**（调用方把任意 SRV 槽指给它们，所以一个着色器文件能服务所有后处理 Pass）、静态采样器 `s0` 线性 Clamp、`s1` 点 Clamp。
  - SSAO：由主深度重建世界点，`cross(ddy, ddx)` 求法线（放在天空早退之前，保证导数在统一控制流里）；世界半径 `clamp(distCam*0.006, 1, 4) * postParams.w`，12 采样黄金角半球 + 交错梯度噪声旋转，视距 550~950 m 淡出；再做 3×3 深度双边模糊。
  - Bloom：`PSBloomPrefilter` **按亮度**（`Luminance(c)`）软膝阈值（0.82 / 膝宽 0.14）从场景提取亮部到 bloom0——不要改回 `max(r,g,b)`：青蓝天空的 B 通道接近 1 但亮度只有 ~0.83，按最大通道会让整片天空自己发光；`PSBloomDown` 盒式降采样到 1/16；`PSBloomUp` 3×3 tent 加法累加回 bloom0。
  - `PSTonemap`：`scene × AO + bloom × postParams.x` → `pow(2.2)` 线性化（允许 >1 交给 ACES 滚降）→ 曝光 `postParams.y` → ACES（Narkowicz 拟合）→ `pow(1/2.2)` → 对比 1.06 → 饱和 `1.06 + 0.70 * smoothstep(0.58, 0.94, 亮度)`（高光回补，抵消 ACES 对青蓝天空/云的去饱和；中性白不变）→ 抖动。
  - `PostPass::Resize` 重建全部 9 张 RT 并重写同槽 SRV（`m_taaRead` 归 0，`Renderer::Resize` 同时 `m_taaHistoryValid = false`）；`Destroy()` 在 `DestroySceneResources` 调用；新增后处理 Pass 时改 `Post.hlsl` 入口 + `PostPass::Create` 的 `makePso`（blendMode 0 覆盖 / 1 加法 / 2 alpha）+ `Renderer::Frame` 调用即可。
- 地形细节法线（M5b，`Terrain.hlsl`）：两层 `Fbm2` 梯度（1.82 / 0.44 m⁻¹，幅值 0.085 / 0.070，等效坡度约 5°）× 各自足迹淡出（0.10~0.30、0.45~1.20 m）× splat 权重（草 1.0 / 岩 0.85 / 沙 0.35 / 水下 0.10），投影到切平面后加回 `N`；在 `SampleShadow` / `StylizedShade` 之前完成。**幅值不要超过 0.12**：再大会把 Cel 色阶与风格化高光切成细长亮纹（首轮实机踩坑记录见 WORKLOG）。
- 植被实例化输入布局（`VegetationPass.cpp` ↔ `shaders/Vegetation.hlsl`）：槽 0 为单株 `VegVertex`（48B：POSITION/NORMAL/COLOR/TEXCOORD），槽 1 为 `VegetationInstance`（48B，`PER_INSTANCE_DATA`，stepRate=1：INSTPOS/INSTYAW/INSTSCALE/INSTSWAY/INSTTINT/INSTKIND/INSTWIND）；阴影用 `ShadowDepth.hlsl::VSMainInstanced`，只读 INSTPOS/INSTYAW/INSTSCALE。
- 植被顶点约定：`color.a` = Ramp 行号（2 草 / 4 岩 / 6 树冠 / 7 树皮），`uv.x` = 植株内归一化高度（风场弯曲权重），`uv.y` = Ramp 渐变参数。
  主深度缓冲是 `R32_TYPELESS`：DSV=`D32_FLOAT`，SRV=`R32_FLOAT`，SRV 写在 `m_srvTableBase + 3`（Resize 时重写同槽位）。
- Ramp LUT 行号约定：`0` Cel 三级色阶（V-23：**R 亮部 / G 阴影部 / B 闭塞暗部**，逐通道成阶）、`1` 海水深度、`2` 草、`3` 沙、`4` 岩、`5` 岩崖、`6` 树冠、`7` 树皮。
- 光照统一走 `common/StylizedLighting.hlsl` 的 `StylizedShade()` / `SampleShadow()` / `ApplyFog()`，
  **不要在单个 Pass 里另写一套**，否则风格会散。

---

## 6. 验证流程（每次改动都要走）

1. **编译**：
   ```powershell
   & "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe" `
       StylizedIsland.vcxproj /nologo /m /v:minimal /p:Configuration=Release /p:Platform=x64
   ```
   （`build.ps1` 是同一套流程的封装；本机没装 cmake，所以 MSBuild 是强制验证通道。）
2. **实机截图**：`Shell` 一旦结束就会杀掉子进程，所以"启动 + 截图"必须写在**同一次**命令里，
   仓库外的临时脚本 `si_capture.ps1 -Exe <exe> -Out <png> -WaitSeconds 8` 就是干这个的，它会顺带打印日志尾。
3. **看日志**：`StylizedIsland\island.log`（或 `bin\island.log`）里确认没有 `ERROR`；`WARN` 只允许"调试层不可用"这一条。
4. **看 HUD**：GPU 总计与各 Pass 耗时、TRI/DC、FPS 是否在预算内（目标 <600k 三角、<150 DC、1080p 60fps）。
5. **截图存放**：`docs/screenshots/Mx_<主题>.png`，并在 `docs/WORKLOG.md` 追加一节（做了什么 / 怎么验证 / 踩了什么坑）。
6. **离线自检四件套**（不建窗口、无 GPU，改对应子系统就跑；全部在 `bin\` 下执行，结果看 `island.log` 与 exit code）：
   ```powershell
   .\StylizedIsland.exe --hero-check                      # 主角资产格式 / 段表（v=5227 f=88）
   .\StylizedIsland.exe --anim-sim                        # 动画状态机时间线断言
   .\StylizedIsland.exe --flow-sim --island 1             # 第一关七阶段全链 + 重开再通关
   .\StylizedIsland.exe --dump-world --island 1 --verify-route   # 关卡数据 + 2 m 网格可达性 + 岩石堵路
   .\StylizedIsland.exe --audio-check                     # 13 种音色：时长/峰值/首尾样本/削波/直流
   ```
   `--audio-check` 判据：峰值 ≈ 0.72、首尾样本必为 0、无满幅样本、最大相邻跳变 < 1.0、直流 < 0.03（改音色后必须 13/13 OK 再提）。

---

## 7. 提交与协作约定

- 分支：`main` 保持可编译可运行；功能分支 `feat/m2-water`、修复 `fix/shadow-acne`。
- 提交信息（中文说明 + 类型前缀）：
  ```
  feat: 新增水面 Pass（分层色 + 白沫 + 菲涅尔）
  fix: 修正 CSM 级联纹素对齐导致的阴影抖动
  docs: 补充协作指南
  ```
- **一次提交只做一件事**：不要把"加 Pass"和"调色板"混在一个提交里，方便回滚与 review。
- 改动清单自检（提 PR 前逐条确认）：
  - [ ] Release 编译 0 warning 新增
  - [ ] 启动截图正常，无全黑/全白
  - [ ] 新文件已加入 `.vcxproj`
  - [ ] 新着色器已随 `shaders/` 一起提交（不是只改了 `bin\shaders`）
  - [ ] 设备丢失路径（`Destroy`/`Create`）未遗漏新资源
  - [ ] **必做：已更新根目录 `README.md` §1「当前状态」表 + 文首「最后更新：日期 + 一句进展」**（状态没同步的 PR 不合入）
  - [ ] 预算表（README §6）已更新（涉及渲染/新增 Pass 时）
  - [ ] `docs/STATUS.md` 与 `docs/WORKLOG.md` 记录了本轮结论与踩坑（`docs/ROADMAP_V2.md` / `PLAN_HERO.md` 里对应条目状态同步）
  - [ ] 改了界面文案 / 按键 → HUD 与 `GameInput.cpp` / `Camera.cpp` 实际键位一致（`UiText.h` 是唯一文案源；含 `%` 的字面量要写 `%%`）
  - [ ] 改了音色（`src/audio/Audio.*`）→ `--audio-check` 13/13 OK
  - [ ] 改了关卡数据（`assets/islands/*.ini`）→ `--verify-route` 岛 1/2 双 PASS（**改 ini 不要用 `sed -i`**，会把整份 CRLF 变 LF；用编辑工具）

---

## 8. 常见问题排查

| 现象 | 原因 | 处理 |
|---|---|---|
| 启动弹窗 + 日志 `CreateGraphicsPipelineState 失败` | 着色器编译报错或输入布局不匹配 | 日志里有 DXC 原文，按行修 `.hlsl`；确认 `bin\shaders` 是最新的 |
| `Close` 返回 `E_INVALIDARG` | `ResolveQueryData` 直接写 UPLOAD 堆（该运行时拒绝） | 先 Resolve 到 DEFAULT(COPY_DEST)，再 `CopyBufferRegion` 到映射上传缓冲（`GpuProfiler` 已这样做） |
| 画面全黑但 HUD 正常 | RT/DSV 未绑定、深度状态残留、或 Pass 里没设根签名 | 检查 `OMSetRenderTargets` 与 `SetGraphicsRootSignature` 顺序 |
| 地形出现深色格线 | 分块 LOD 之间有 T 型裂缝，露出被阴影压暗的裙边 | 当前用统一密度网格规避；重做 LOD 时必须做接缝吸附 |
| 远处出现方形亮/暗块 | 海洋平台与海床顶点色/高度不一致 | 两者 AO 与高度对齐（见 `Terrain::BuildMesh`） |
| 阴影抖动/爬行 | 光源矩阵未纹素对齐 | 见 `ShadowPass::Update`：投影原点按 `2/2048` 量化后再平移矩阵 |
| 中文变乱码 | 用 shell 批量替换源码（PowerShell 默认编码） | 只用编辑工具改源码，不要 `Set-Content` 批量改 |
| 截图抓到对话框 | 启动即抛异常，主窗口未显示 | 先看日志修错误 |

---

## 9. 路线图（下一步做什么）

1. ~~**M2**：水面 Pass（分层深度色、岸边白沫、双层法线、菲涅尔、浅水焦散）+ 卡通云（云穹 FBM + 视差云团）。~~ ✅ 已完成（见 WORKLOG M2）
2. ~~**M3**：植被（树干 7 边锥柱 + 4 团 icosphere 树冠；灌木 2 团；草簇 3 扇叶；岩石 20 面低模；全部 Instanced + 风场顶点动画 + 双面草光照 + 阴影投射）。~~ ✅ 已完成（见 WORKLOG M3）
   辅助接口：`Terrain::HeightAt / NormalAt / SplatAt` 可用于贴地与按地表类型散布；新植被直接往 `Vegetation::Scatter` 里加规则即可。
3. ~~**M4**：道具（和风地标全套：鸟居/石灯/水井/小祠/地藏/长椅/樱花/竹/倒木/木拱桥/芦苇/石墙/栅栏 + 程序化小帆船）+ 接触阴影 + 只对道具生效的 1~2px 细描边 + 风摆/船随波 + 道具投影。~~ ✅ 已完成（见 WORKLOG M4 与 [ASSETS.md](ASSETS.md)）
   辅助接口：`Props::Load / Place`（种子同地形）、`Props::Instances / MeshCount / Draw`；加道具改 `tools/bake_props.py` 的 `PROPS` 清单重新烘焙，再在 `Props::Place` 加摆放规则。
4. ~~**M4.5**：风之杖 HD 方向融合——卡通动态海水（Voronoi 泡沫格网 + 深蓝暗环 / Cel 涌浪色带 / 顺风白浪 / 岸线同心泡沫环 / 小船泡沫环）、岩石水密修复（80 面块面）、道具整体放大 ~1.5× 与木桥提亮。~~ ✅ 已完成（见 WORKLOG「M4 复核 + 风之杖 HD 海水」、PLAN §8）
5. ~~**M5**：M5a HDR 中间缓冲 + SSAO + Bloom + ACES；M5b TAA（抖动投影 + 历史重投影 + 邻域 clamp）+ 全屏深度/法线描边（Roberts Cross）+ 地形细节法线。~~ ✅ 已完成并实机确认（见 WORKLOG「M5a 后处理」「M5b」各节）。
6. ~~**M6**：HUD 调参（太阳角/时段/色板/Cel 阶数/雾/风/种子 + 后处理参数 Bloom/曝光/SSAO 强度）+ 预设对比图。~~ ❌ 已取消并回退（2026-12-25）：后续按游戏做、场景固定，不做运行时环境调参；`Renderer::RecomputeSun` 只在 `Init` 按固定太阳角算一次，`1/2/3` 与方向键调太阳已移除（`R` 只复位相机）。
7. **M7**：预算实测与收口（三角/DC/显存/帧时）、设备丢失恢复演练。~~已完成~~ 🚧 代码与文档：`docs/PERFORMANCE.md`；设备丢失重建收敛为 `Renderer::RebuildGpuResources(bool waitForGpu)`（`HandleDeviceLost()` 传 `false`，演练 `DrillDeviceLost()` 传 `true` 先 `Flush`），`F9` 手动 / `--test-device-lost` 自动触发；HUD 的 `VRAM … MB` 来自 `Device::LocalVideoMemoryUsedMB()`（`IDXGIAdapter3::QueryVideoMemoryInfo`，每 0.5 s 一次）。**新增 GPU 资源时务必同时补进 `Destroy*`**，否则 F9 演练会暴露泄漏（看 HUD `VRAM` 是否逐次上涨）。
8. **玩法线（M8+，`ROADMAP_V2.md`）**：`P0` 止血 / `P0.5` 漫游镜头 / `P1` 世界运行时接线 / `P1.5` 主角 KayKit Knight / `P2` 第一关目标链（V-12~V-19）/ `P3` 赛璐璐阴影 Tier 1（V-20~V-27）/ `P4` 氛围（V-28~V-32）/ `P5` 收口（V-33~V-37，已提交 `main` `0eb235d`）**均已完成并实机确认**；`P5+` V-43 山顶过曝修复、V-17 可选 `save.ini` 落盘存档亦已完成（工作区未提交）。可选未做：V-22（PCSS）、V-26（云影，已评估回退）、V-30（god rays，已评估回退）、多岛加载。
9. **下一步方向（P5 之后）**：多岛加载与换岛流程、Boss/战斗（若课时允许）、720p~1440p 分辨率适配复测。

---

## 10. 资源与归档

- 仓库外的参考代码与旧课程项目（IslandTycoon + `d3d12book_2ed-main`）已归档在 `D3d12小组作业\资源\`
  下的 `legacy_island_tycoon/`（与仓库同级，不在仓库内），**与本工程无代码复用**，不参与构建，也不要 `#include` 里面的头文件。
- 本工程的一切运行时数据（高度场、splat、Ramp、网格）都在启动时由代码生成；**唯一例外**是 M4 道具网格：
  来自本地 `资源/场景素材/` 的 SakuraRally（MIT）/Quaternius（CC0）glb 的离线烘焙产物 `assets/props.siprop`
  （小帆船为 `tools/bake_props.py` 内程序化生成），详见 [ASSETS.md](ASSETS.md)；
  `bin/` 与 `obj/` 已被 `.gitignore` 排除，仓库里只提交源码、着色器、脚本、烘焙产物与截图。
