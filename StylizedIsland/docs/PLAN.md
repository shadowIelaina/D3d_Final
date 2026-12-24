# StylizedIsland（风之屿）· 技术方案与工程结构（v0.1 · 待确认）

> 独立新工程，不复用 `d3d12book_2ed-main`，不改动现有 IslandTycoon 工程。
> 目标：原生 D3D12 + SM6.6/DXC，从零程序化生成 400m 海岛，二次元风格化渲染（对标《原神》），
> **并在 M4.5 起融合《塞尔达传说：风之杖 HD》的渲染方向**——卡通动态海水（泡沫格网 / 涌浪色带 / 同心泡沫环 / 物体交界面泡沫）、
> 明快高饱和的海洋色板与圆润的道具比例，详见 §8。
> 本机环境已核实：VS2022 Community（MSVC 14.44）、Windows SDK 10.0.26100（含 `dxc.exe` / `dxcompiler.dll`）；`cmake` 未安装。

---

## 0. 风格与验收锚点（写进每个 Pass 的硬指标）

| 维度 | 规格 |
|---|---|
| 色板 | 高饱和通透：青蓝天、黄绿→翠绿草地、米白沙滩、浅碧→深蓝分层海；暖金阳光 + 冷蓝紫阴影，暗部抬升（阴影色不低于 L≈0.35） |
| 光照 | 半兰伯特 + 2~3 阶 Cel 色阶（ramp 贴图采样，边界锐但不锯齿）+ 收敛型风格化高光块（GGX 降级为 Blinn 高光 × 色阶门限）+ 暖色 Rim（菲涅尔 × 主光向） |
| 材质 | 纵向/顶部渐变（树冠顶亮黄绿、干根深梢浅）+ 顶点色色相/明度抖动 + 低频噪声；**禁止**纸纹/颗粒/笔触 |
| 描边 | 全屏后处理：深度+法线 Roberts Cross 边缘，1~1.5px，随距离衰减；**仅对带 Stencil=1 的类别生效**（遗迹/栈桥/岩石/木船）；草/树冠/水不描边；M4 已先用 inverted-hull 对道具做 1~2px 细描边 |
| 阴影 | CSM 3 级（8/20/60m 分段，2048²，3×3 PCF，texel 对齐防抖动）+ 贴地接触阴影（物体底部低分辨率 blob 叠加） |
| 云 | 天空穹 FBM 云（密度梯度双色：白亮顶 / 淡蓝底）+ 3~5 朵 Instanced Billboard 蓬松云团做视差，缓慢漂移 |
| 水面 | 深度分层色（浅碧透沙底暖色→深蓝）+ 岸边白沫带（深度阈值 × 噪声）+ 双层滚动法线 + 菲涅尔 + 浅水焦散（噪声调制沙床亮度）；**M4.5 起升级为风之杖 HD 风格卡通动态海水**（见 §8：Voronoi 泡沫格网 + 深蓝暗环、Cel 涌浪色带、顺风白浪、岸线同心泡沫环、物体交界面泡沫环） |

**验收（对应任务书 §六）**：1080p 60fps；三角 < 600k；draw call < 150；显存 < 1.5GB；画面一眼“原神味”；每个里程碑编译 + 实机截图验证，不留伪代码。

---

## 1. 技术选型与硬性约束

- **API**：Win32 + DXGI 1.6 Flip Model（`FLIP_DISCARD` + `ALLOW_TEARING`）+ D3D12 Feature Level 12_2；3 帧资源环形缓冲。
- **零第三方**：不用 ImGui/DirectXTK/d3dx12.h/D3D12MA。
  - 数学用 **DirectXMath**（随 Windows SDK 提供，无需下载，视为系统库）；
  - 自写最小 D3D12 辅助层（资源屏障构造、根签名序列化、上传环形缓冲、线性 GPU 分配器、描述符分配器、PSO 缓存）；
  - HUD 用**自绘 5×7 位图字体**（内嵌字模表）+ 正交全屏 Quad 绘制，键盘调参（F1 显隐、方向键改值）。
- **着色器**：独立 `.hlsl`；启动时用 **DXC 运行时编译**（`dxcompiler.dll` 从 SDK 10.0.26100 拷到 `bin/`，和现有工程同一套已验证方案）；编译失败弹窗并打印 DXC 错误原文。
- **构建**：两份入口——
  - `CMakeLists.txt`（VS2022 generator，供有 cmake 的环境）；
  - 手写 `StylizedIsland.vcxproj` + `build.ps1`（本机无 cmake，用它做**强制编译验证**通道）。
- **错误处理**：`ThrowIfFailed` + 全链路 HRESULT 文本化；设备丢失（`DXGI_ERROR_DEVICE_REMOVED/HUNG`）时保存调参 → 重建 Device/SwapChain/全部 GPU 资源 → 恢复；上传/资源创建均检查。
- **GPU 计时**：每 Pass `BeginQuery(DOUBLE)` Timestamp ×2，HUD 显示各 Pass 毫秒。

---

## 2. 目录结构

```
StylizedIsland/
├─ CMakeLists.txt                  # VS2022 generator
├─ StylizedIsland.vcxproj(.filters)# 无 cmake 时的 MSBuild 验证通道
├─ build.ps1 / run.ps1             # 一键编译 / 启动（找 MSBuild、拷 dxcompiler.dll）
├─ README.md                       # 构建说明 + 操作说明
├─ docs/PLAN.md                    # 本文件
├─ shaders/
│  ├─ common/Common.hlsl           # 常量缓冲、Bindless 堆、采样器、数学工具
│  ├─ common/SharedTypes.h         # C++/HLSL 共享结构（PerFrame/PerPass/PerObject/Material/Instance）
│  ├─ common/StylizedLighting.hlsl # 半兰伯特 + Cel Ramp + 高光块 + Rim + CSM 采样 + 雾
│  ├─ common/Noise.hlsl            # 值噪声/fBm/域扭曲/curl（风场与云共用）
│  ├─ Terrain.hlsl  Vegetation.hlsl  Grass.hlsl
│  ├─ Water.hlsl    Sky.hlsl        CloudBillboard.hlsl
│  └─ post/FullscreenVS.hlsl  Outline.hlsl  Ssao.hlsl  Bloom.hlsl  Taa.hlsl  Tonemap.hlsl
├─ src/
│  ├─ main.cpp                     # WinMain + 主循环 + 设备丢失重载
│  ├─ core/                        # Window Input Timer Log Device SwapChain CommandQueue
│  │                               # GpuAllocator(线性/默认堆) DescriptorAllocator PsoCache
│  │                               # RootSignatureBuilder FrameResources Uploader
│  ├─ render/                      # Renderer(帧编排)  RenderGraph(顺序 Pass + Barrier 批处理)
│  │                               # FullscreenQuad  GpuProfiler(Timestamp)
│  ├─ scene/                       # Scene  Camera  Terrain(+TerrainGen)  Vegetation  GrassField
│  │                               # Water  Sky  Clouds  Props(拱门/栈桥/木船/岩石集)
│  ├─ passes/                      # CsmShadowPass BasePass SkyPass CloudPass WaterPass
│  │                               # OutlinePass SsaoPass BloomPass TaaPass TonemapPass HudPass
│  ├─ shading/                     # RampBaker(色阶/渐变 ramp 贴图)  VertexColorUtil  MaterialLib
│  └─ ui/                          # BitmapFont(内嵌字模)  Hud  Tuner(参数/预设)
└─ assets/                         # 运行时烘焙产物缓存（splat/height/ramp/normal，git 忽略）
```

模块边界：`core` 不依赖 `scene`；`passes` 只依赖 `core + render`；`scene` 只产出几何/材质数据；`Renderer` 负责 Pass 编排与依赖。

---

## 3. 渲染管线（Pass 顺序与资源）

```
[Frame CB 更新] → CSM 阴影 ×3 → BasePass(颜色+法线MRT, 写Stencil=1的描边类别)
→ 天空+云穹 → 云团 Billboards → 水体(OIT 简化: 深度分层+透明混合)
→ SSAO(半分辨率, 深度重建法线) → 描边合成(全屏) → Bloom(5级) 
→ TAA(抖动投影+历史重投影) → Tonemap(ACES) + Gamma → HUD → Present
```

| Pass | 目标 | 关键点 |
|---|---|---|
| CSM ×3 | 3×2048² D32 | 8/20/60m 级联，正交包围球拟合 + texel snapping；3×3 PCF + 法线偏移 |
| BasePass | HDR RT + 世界法线 RT + Depth | 单遍前向（无完整 GBuffer）；材质走 Bindless 索引；Stencil 标记描边类别 |
| Sky | HDR | 解析天空渐变 + 太阳盘/光晕 + 穹顶 FBM 云（密度双色 + 缓慢平移） |
| Cloud Billboards | HDR | 3~5 朵，视差放置，两色卡通贴图（程序化生成 puff 贴图，2048 atlas） |
| Water | HDR | 深度差分层色、岸线泡沫、双层滚动法线、菲涅尔、浅水焦散；不描边 |
| SSAO | 半分辨率 R8 | 8 采样 + 双边模糊，合成权重随距离衰减 |
| Outline | 全屏 | Roberts Cross 深度+法线，1~1.5px，Stencil=1 掩码，距离衰减 |
| Bloom | 1/2~1/32 金字塔 | Karis 均值阈值 + 上采样相加，强度 0.06~0.1（克制） |
| TAA | 历史 RT ×2 | Halton(8) 抖动投影；相机 + 顶点风动画用深度重投影求速度；云/水/草 Stencil 排除，历史 clamp |
| Tonemap | LDR | ACES 近似 + 暗部抬升曲线 + Gamma 2.2；**无**颗粒/纸纹 |

**同步与内存**：每帧 1 个 `ID3D12GraphicsCommandList`（顺序单队列）；Barrier 由 RenderGraph 按资源状态表批量提交；常量走每帧线性上传环（3 帧槽）；实例缓冲/网格常驻默认堆；描述符堆双份（当前帧 shader-visible + 增长式持久区）。根签名：单图形根签名（Frame CBV b0 / Pass CBV b1 / Object CBV b2 / Material SRV t0 / Instance SRV t1；CBV_SRV_UAV 与 Sampler 均为 HEAP_DIRECTLY_INDEXED）。

---

## 4. 程序化资产方案（几何预算对齐 §二）

| 资产 | 做法 | 预算 |
|---|---|---|
| 地形 | 400m 直径；1024² 高度场生成（径向衰减 + 域扭曲 fBm 5 octave + 简化水力侵蚀：热侵蚀 20 次迭代 + 8 向流水搬运近似）；chunk 9×9（32×32 格/块，格距 1.4m），近中远 3 级 LOD | 80k~110k tri |
| 地表分层 | 高度/坡度/湿度 → 4 通道 splat 权重烘焙 1024²（水下礁石/沙滩/草甸/岩崖），ramp 调色板贴图（256×8 RGBA，含 Cel 色阶带）软混合无接缝；细节法线由高度场差分烘焙 1024² RG8 | 贴图 ~10MB |
| 阔叶树 | 树干 7 边柱（根粗梢细、顶点色渐变）+ 树冠 3~5 个 subdivision-1 icosphere 变形合并；顶部亮黄绿→底部青绿顶点色 + 低频噪声 | 350~550 tri/棵 ×300 |
| 灌木/岩石 | 灌木=2~3 小球变形；岩石=12~30 面多面体（Chaikin 简化倒角）+ 平面化法线 + 三色 ramp | 20~80 tri/块 |
| 草 | 每簇 3 扇叶 ×2 tri = 6 tri，Instanced 3 万簇（180k tri），按 chunk 距离剔除；顶点风场：`sin(worldPos.xz*0.3+time*2.2+phase)`，幅度 ∝ 顶点高度² | 180k tri |
| 遗迹/栈桥/木船 | 模块化低模（柱/梁/拱券/船体 8 段截面）拼装，倒角 1 段；带 Stencil=1 参与细描边 | 单件 300~800 tri |
| 云团 | 程序化 puff 贴图（径向 fBm 梯度 ×3 圆叠加）烘焙 2048 atlas；3~5 张 billboard | — |

总预算：地形 100k + 草 180k + 树 165k + 岩石/道具 60k + 水/云/天空 40k ≈ **545k tri**；draw call ≈ 40~60（Instanced 合并后）。

**显存预算（1080p，目标 < 1.5GB）**：几何 220MB、贴图 120MB、CSM 3×16MB、HDR/Bloom/TAA/SSAO RT ~120MB、上传/动态 100MB、驱动余量 400MB。

---

## 5. 里程碑与验证方式（每个里程碑都编译 + 实机截图）

| # | 里程碑 | 内容 | 验证 |
|---|---|---|---|
| M0 | 骨架 | Window/SwapChain/清屏/HUD 字体/GpuProfiler | 1080p 出头画面，FPS/Pass 计时显示 |
| M1 | 地形+天空 | 高度场/侵蚀/splat/ramp/CSM×3/天空渐变 | 截图：分层地形 + 3 级阴影 |
| M2 | 海+云 | 分层海水/泡沫/焦散/法线；云穹+云团 | 截图：海岸白沫、浅水透沙、卡通云 |
| M3 | 植被 | 树/灌木/草 实例化 + 风场 + 双面草光照 | 截图：风动草地、树冠渐变 |
| M4 | 道具 | 遗迹拱门/栈桥/木船/岩石组 + 接触阴影 | 截图：剪影焦点 + 克制描边 |
| M4.5 | 风之杖 HD 方向融合 | 卡通动态海水（Voronoi 泡沫格网 + 深蓝暗环 / Cel 涌浪色带 / 顺风白浪 / 岸线同心泡沫环 / 小船泡沫环）；岩石水密修复；M4 道具整体放大 ~1.5×、木桥提亮 | 截图：海面有风之杖式泡沫圈与流动色带，道具比例自然 |
| M5a | 后处理基础 | HDR 中间缓冲（RGBA16F）→ SSAO（半分辨率 + 双边模糊）→ Bloom（4 级金字塔，顺带让白沫/高光带风之杖 HD 式柔光）→ 合成 + ACES 色调映射（显示参考色 → 线性 → ACES → 显示空间，轻量对比/饱和补偿） | 截图：柔光克制、边缘干净；`B`/`N` 可 A/B 对比 |
| M5b | 后处理收尾 | TAA（Halton 抖动 + 历史重投影 + 邻域 clamp，云/水/草排除）+ 全屏深度/法线描边（Roberts Cross，接替/补充 inverted-hull）+ 地形细节法线 | 截图：边缘干净、无鬼影 |
| M6 | HUD 调参 | 太阳角/时段/色板/Cel 阶数/雾/风/种子 键盘调参 + 预设 | 录 3 张晨/午/黄昏对比图 |
| M7 | 性能与收口 | 预算内实测（三角/DC/显存/帧时）+ 设备丢失恢复演练 | 提交 FPS 与 Pass 耗时表 |

---

## 6. 主要风险与对策

1. **TAA 鬼影（草/水/云）**：这三类写 Stencil=2 并在 TAA 里跳过历史累积，按 4px 邻域 clamp；相机速度重投影期初用抖动矩阵 + 深度反算，不做运动矢量缓冲（静态场景足够）。
2. **草过绘制**：草用预乘 top-vertex color、无 alpha test；按 chunk 距离密度递减（远 chunk 每簇减到 2 叶），单帧 < 180k tri。
3. **描边"太旷野之息"**：只在 Stencil=1 类别生效 + 颜色取阴影色（`#2A2F45` 的 8% 混入）而非纯黑，宽度随距离 1.5→1px 衰减，符合任务书"极克制"。
4. **Cel 色阶锯齿**：ramp 贴图 3 阶带 2px 过渡（1024⁴ 采样 + 各向异性），不用硬 step。
5. **无 cmake 本机**：用 `.vcxproj + build.ps1` 作为编译验证主通道；如安装 cmake 可零改动切换（CMakeLists 同步维护）。
6. **DXC 运行时 PDB 缺失**：沿用容错方案（不产出 PDB 不报错，仅用于 PIX）。

---

## 7. 待确认项

1. **工程位置**：`C:\Users\lwf\Desktop\D3d_Final\StylizedIsland\`（与 `d3d12book_2ed-main` 并列），是否 OK？
2. **构建通道**：CMakeLists + 自带 `.vcxproj`/`build.ps1`（本机无 cmake，用它做编译验证）——是否接受？
3. **交付节奏**：按 M0→M7 里程碑逐个编译截图交付（推荐），还是一次性出全量代码再验证？
4. **TAA/SSAO 精简度**：可接受"相机-only 重投影 TAA + 半分辨率 SSAO"（推荐，画质差距小、风险低），还是要完整运动矢量 TAA？

---

## 8. 风之杖 HD 融合方向（M4.5 起，渲染方向 + 任务列表）

底色仍是《原神》式明亮赛璐璐，但海洋与航海元素向《塞尔达传说：风之杖 HD》靠拢。参考要点（来自公开拆解与复刻）：
风之杖的海面由「深蓝底色 + 成圈的白沫格网 + 格网下一层深色环纹」构成，格网用位移/噪声扭动并缓慢漂移；
岛屿边缘有多层随浪拍岸的同心泡沫环；物体（船/礁石）与水面相交处画白环；HD 版进一步加了真实起伏的涌浪、
更饱和的海色与柔光。对应到本工程的实现：

| 项 | 风之杖 HD 特征 | 本工程实现（`shaders/Water.hlsl`） | 状态 |
|---|---|---|---|
| 泡沫格网 | 深蓝海面上成圈的白色泡沫线 + 线下一圈深蓝暗环，随流漂移扭动 | 域扭曲 Voronoi 胞元（`cell = 34 m`，漂移 + 两层 fbm 扭曲），`F2-F1` 细线 → 白沫，宽一档的边带 → 乘 `(0.70,0.80,0.93)` 深蓝暗环；大尺度噪声控制覆盖成片出现；120~260 m 距离淡出、浅水淡入 | ✅ M4.5 |
| 涌浪色带 | 海面大块明暗缓慢滚动，不是静态渐变 | 3 组解析长波叠加 `SwellField`，`smoothstep(0.50,0.57)` 切 Cel 色带乘 `0.90~1.08` | ✅ M4.5 |
| 顺风白浪 | 沿风向的白色浪条 / 波峰白冠，稀疏 | 风向 `(0.86,0.50)` 拉长的 fbm 条纹 + 波峰遮罩，仅深水、远距淡出 | ✅ M4.5 |
| 岸线泡沫 | 岛屿边缘多层同心泡沫环，向岸/向海滚动 | 原舌状白沫 + `sin(水深·4.4 − 1.7t + 噪声)` 同心环（0~3 m 水深） | ✅ M4.5 |
| 物体交界泡沫 | 船/礁石周围一圈白环 | `PerFrameConstants.waterFx`（船世界 XZ、半径、强度）→ 随波脉动 + 噪声破口的白环与船底内侧泡沫 | ✅ M4.5（目前只跟一艘小帆船） |
| 柔光/高饱和海色 | HD 版白沫与高光带柔光，海色更艳 | 留到 M5 Bloom；海色沿用 Ramp 行 1 的浅碧→深蓝高饱和渐变 | ⬜ M5 |
| 海面几何起伏 | HD 版有真实顶点位移的涌浪 | 当前是全屏解析平面（只有法线/色带，无几何位移）；可选项：M5 后评估是否加解析网格 | ⬜ 可选 |
| 航海经营元素 | 船、海鸥、浪花、可交互物 | M6 起：小船可沿海岸移动并拖出航迹泡沫（`waterFx` 扩成多船/航迹点）、海鸥/浪花粒子、可拾取木桶/宝箱 | ⬜ M6 |
| 整体比例与道具 | 圆润、稍夸张的道具比例 | M4 道具统一放大 ~1.5×（鸟居 1.6 / 木桥 1.6 / 船 1.55 / 樱花 1.35~1.68 …），岩石改为 80 面圆润块面 | ✅ M4.5 |
| 调参入口 | — | M6 HUD 调参增加：泡沫格网尺寸/覆盖、涌浪强度、白浪阈值、岸线环速度、船泡沫环半径 | ⬜ M6 |
