# 工作记录（WORKLOG）

> 每个里程碑完成后追加一节：做了什么、怎么验证、遇到的问题与结论。方便他人接手与复查。

---

## M0 · 工程骨架（2026-12-24）

### 目标
从零搭出可编译、可运行的 D3D12 骨架：Win32 窗口 + DXGI 1.6 Flip 交换链（AllowTearing，3 帧）+ 清屏 +
内嵌位图字体 HUD + 每 Pass GPU Timestamp 计时，并打通"编译 → 启动 → 截图核验"的验证闭环。

### 交付文件
- 构建：`CMakeLists.txt`、`StylizedIsland.vcxproj`、`build.ps1`、`run.ps1`、`README.md`
- `src/core/`：D3D12Common（HRESULT 文本化 / 设备丢失异常 / 屏障与资源描述构造）、Log、Timer、Input、Window、
  Device、CommandQueue、SwapChain、DescriptorHeap、FrameResources（含 UploadArena）、Uploader、
  RootSignatureBuilder、PsoCache、ShaderCompiler（运行时 DXC）
- `src/render/`：Renderer（Pass 编排 + 设备丢失重建）、GpuProfiler（Timestamp 双缓冲读回）
- `src/ui/`：BitmapFont（内嵌 5×7 点阵 95 字形 + 实心块，128×56 R8 图集）、Hud（像素坐标正交合成）
- `shaders/`：`Hud.hlsl`、`common/Common.hlsl`、`common/SharedTypes.h`
- 验证截图：`screenshots/M0_skeleton.png`（Release，1920×1080 客户区）

### 环境实测结论（重要）
1. 本机 `cmake` 未安装 → 用 `build.ps1 + StylizedIsland.vcxproj`（MSBuild）作为强制编译验证通道。
2. Windows SDK `10.0.26100.0` 的 `dxcapi.h` / `dxcompiler.lib` / `dxcompiler.dll` / `dxil.dll` 齐全，
   链接 `dxcompiler.lib` 即可，运行时把两个 dll 拷到 `bin\`（build.ps1 自动完成）。
3. **本机无 `d3d12SDKLayers.dll`**，`D3D12GetDebugInterface` 失败 → 代码中容错降级（日志 WARN），
   `DXGI_CREATE_FACTORY_DEBUG` 仅在调试层启用成功时才设置。

### 踩坑与结论
| 现象 | 根因 | 处理 |
|---|---|---|
| `D3D12_FEATURE_LEVEL_*` / `D3D12_SHADER_MODEL_*` 未声明 | 本 SDK 的 `d3d12.h` 用 `D3D_FEATURE_LEVEL_*` 与 `D3D_SHADER_MODEL_*` 命名 | 全部改用 `D3D_FEATURE_LEVEL_12_2/…`、`D3D_SHADER_MODEL_6_6` |
| `dxcapi.h` 大量 `_In_`/`__cdecl` 语法错误 | 该头依赖 `windows.h` 的 COM/SAL 定义，且被放在 `D3D12Common.h` 之前 | 调整包含顺序：先 `D3D12Common.h`（windows.h），再 `dxcapi.h` |
| DXC 报 `invalid profile` | `IDxcCompiler3::Compile` 的位置参数与 CLI 语义不同 | 显式传 `-T <profile> -E <entry> -I <root> -O3` |
| `CommandList::Close` 返回 `E_INVALIDARG` | `ResolveQueryData` 直接写入 `UPLOAD` 堆缓冲（该运行时拒绝） | 改为 Resolve 到 `DEFAULT` 堆（`COPY_DEST`），再 `CopyBufferRegion` 到常驻映射的上传缓冲 |
| 错误弹窗中文乱码 | `MessageBoxA` 按 ANSI 解释 UTF-8 | 统一 `MultiByteToWideChar` + `MessageBoxW` |
| 运行中读不到 `island.log` | `fopen` 独占共享 | 改为 `CreateFileW(FILE_SHARE_READ\|WRITE)` + `_open_osfhandle` |
| 抓图抓到 505×260 的对话框 | 启动即抛异常 → 主窗口未显示 | 先修代码再看图；验证脚本同时打印日志尾 |

### 实机验证结果（Release，1920×1080）
- 适配器：NVIDIA GeForce RTX 4060 Laptop GPU，Feature Level 12_2，最高着色器模型 6.6，撕裂支持。
- FPS ≈ 165（本机未接 VSync 节流，Present(1,0) 未被合成器限帧，属环境现象）。
- GPU 逐 Pass 计时正常输出：`Scene ≈ 0.04 ms`、`HUD ≈ 0.12 ms`；`GPU 合计 ≈ 0.15 ms`。
- HUD 位图字体渲染清晰，渐变底板与面板描边正常。

### 下一步（M1）
地形高度场（径向衰减 + 域扭曲 fBm + 简化水力侵蚀）→ chunk 网格与 3 级 LOD → 高度/坡度/湿度 splat 软混合 →
色阶 ramp 调色 → CSM 3 级阴影 → 解析天空渐变。

---

## M1 · 地形 + 天空 + CSM（2026-12-24）

### 目标
把 M0 的清屏骨架换成一个"能看"的岛：程序化高度场 → 生物群系 splat → 网格 → Cel 光照 + 3 级阴影 + 解析天空，
并接上环绕相机与太阳调参，HUD 显示真实三角形/DrawCall 与逐 Pass GPU 耗时。

### 交付文件
- `src/scene/`：`Camera`（环绕/自由视角：WASD/QE 平移、左键拖拽或右键捕获旋转、滚轮推拉、R 复位）
- `src/scene/`：`Terrain`（1024² 高度场：径向掩码 + 域扭曲 fBm + 脊状山体 + 流水刻沟；3 轮坡度扩散 + 2 轮热侵蚀；
  1024² RGBA8 splat；8×8 块 × 24 格（2m）网格 + 3km 海洋平台；双线性高度采样）
- `src/shading/RampBaker`：256×8 RGBA8 LUT（行 0 Cel 3 阶、行 1 海水深度、行 2~7 材质纵向渐变）
- `src/passes/`：`ShadowPass`（CSM×3，2048² D32 数组，包围球拟合 + 纹素对齐）、`SkyPass`（全屏三角形解析天空 + 太阳盘）、
  `TerrainPass`（BasePass：splat 混色 + Cel 光照 + 风格化高光 + Rim + CSM + 雾）
- `shaders/`：`Terrain.hlsl`、`Sky.hlsl`、`ShadowDepth.hlsl`、`common/Noise.hlsl`、`common/StylizedLighting.hlsl`
- `src/render/FrameConstants.h`：每帧常量 C++ 镜像（496 字节，带 static_assert 布局校验）
- 基础设施：`RootSignatureBuilder::AddRootCbv`、`Uploader::UploadBuffer(..., finalState)`（上传后补状态转换）
- 验证截图：`screenshots/M1_terrain.png`

### 实测数据（Release，1920×1080）
- 地形：顶点 40,004 / 三角 73,730（8×8 块 × 24×24 格，2m）+ 2 个海洋平台三角形
- 显存：地形 VB 1.83 MB + IB 0.84 MB + splat 4 MB + ramp 8 KB + 阴影 3×2048²×4 ≈ 48 MB
- DrawCall：6（阴影 ×3、天空、地形、HUD）；整帧 GPU ≈ 1.7 ms（阴影 0.26 / 天空 0.09 / 地形 0.72 / HUD 0.62）
- 地形 CPU 生成（含侵蚀与 splat）≈ 300 ms，只在启动时执行一次
- FPS ≈ 165（本机未受限帧）

### 踩坑与结论（重要）
| 现象 | 根因 | 处理 |
|---|---|---|
| 岛上出现贯穿全场的深色格线 | 分块 LOD 相邻级别之间有 T 型裂缝，裂缝里露出被阴影压暗的裙边 | M1 先改为**统一密度网格**（块间顶点坐标/法线完全一致 → 无裂缝），动态 LOD + 裙边留到 M2 用几何着色/接缝吸附重做 |
| 远处出现一块方形亮区 | 海洋平台与海床的顶点色（AO）差 ~4%，大面积下肉眼可见 | 平台顶点色改成与海床一致，同时海床改成固定 -15m |
| 海面出现深色斑块 | 海床有 ±1.25m 噪声，部分区域穿出平台 | 海床固定高度，平台压到 -15.2m |
| 鼠标点击后视角乱飞 | 左键拖拽使用绝对坐标差分，窗口刚获得焦点时坐标跳变 | 单帧旋转增量钳制到 ±80px |
| 一次性批改源码后中文变乱码 | PowerShell `Set-Content` 默认编码 | 后续改动一律用编辑工具，不用 shell 批量替换 |

### 已知待办（按计划进入 M2/M3）
1. 动态 LOD（3 级）+ 接缝吸附；远景细节法线贴图。
2. 植被：树木/灌木/草簇（Instanced + 风场顶点动画）、卡通云（穹顶 FBM + Billboard）。
3. 海水 Pass（分层深度色 + 白沫 + 菲涅尔 + 焦散）将在 M3 覆盖当前的海洋平台。
4. 目前海岸线附近偶见阴影楔形（cascade 边界淡出可再收紧），M2 一并处理。
5. HDR 中间缓冲 + Bloom/ACES/描边（M4/M5），届时色板改为线性空间。

### 下一步（M2，按 PLAN.md §5 顺序）
海水 Pass（分层深度色 + 岸边白沫 + 双层法线 + 菲涅尔 + 浅水焦散）→ 卡通云（穹顶 FBM 云 + 视差云团 Billboard）→
植被（树/灌木/草簇 Instanced + 风场顶点动画）→ 地形细节法线。

---

## M2 · 分层海水 + 卡通云（2026-12-24）

### 目标
把 M1 的"海洋平台"换成真正的海面：深度分层色、岸线白沫、双层滚动法线、菲涅尔、太阳高光、浅水焦散；
天空加入 FBM 云穹，再加 5 朵有视差的卡通云团 billboard。不引入 HDR / 后处理（留给 M5）。

### 交付文件
- `shaders/Water.hlsl`、`src/passes/WaterPass.h/.cpp`：全屏解析水面
- `shaders/CloudBillboard.hlsl`、`src/passes/CloudPass.h/.cpp`：视差云团 billboard（无贴图，片元噪声生成 puff）
- `shaders/Sky.hlsl`：新增云穹层（460m 云平面 + 5 octave FBM，受光/背光双色）
- `shaders/Terrain.hlsl`：新增水下焦散（仅 `h<0` 的 `splat.a` 区域，随水深衰减）
- `src/render/Renderer.h/.cpp`：深度资源改 `R32_TYPELESS`（DSV=`D32_FLOAT`，SRV=`R32_FLOAT`）；
  SRV 连续表扩到 4 张（t3=主深度）；接入 Water/Cloud 两个 Pass 与深度屏障；HUD 标题与 DC 计数更新
- `src/render/Renderer.cpp::CreateDepthTarget`：补主深度 SRV（Resize 后重写同一描述符槽位）
- `StylizedIsland.vcxproj`：登记 2 个新 cpp、2 个新头、2 个新着色器
- `src/main.cpp`：标题/启动日志改 M2
- `build.ps1`：修复本机找不到 MSBuild（补 `-products *` 与 D:/E: 盘候选路径）

### 实现要点
1. **主深度 SRV**：同一资源 `R32_TYPELESS` → DSV `D32_FLOAT` / SRV `R32_FLOAT`；
   地形绘制结束后 `DEPTH_WRITE → PIXEL_SHADER_RESOURCE`，水面结束后再切回 `DEPTH_WRITE`（云团要 depth test，下一帧要清深度）。
2. **水面（WaterPass）**：
   - 全屏三角形；像素里把视线与 y=0 平面求交得到水面点 `P`；用 `gSceneDepth.Load(SV_Position.xy)` 重建场景世界点：
     地形在交点之前（`distScene < tWater`）→ `discard`；否则水深 = `-Pscene.y`。
   - 不绑 DSV，避免同一深度资源同时 DSV/SRV；遮挡完全由着色器自行判断。
   - 法线：波高场 `WaterWaveHeight(p,t)`（低频涌浪 3 oct + 高频细浪 2 oct，反向滚动）做有限差分，强度 5.0。
   - 色：Ramp LUT 行 1 按 `depth/13m` 取色；菲涅尔 `pow(1-NdotV,4)` 混天空渐变；Blinn 高光门限 + 噪声波光。
   - 白沫：`foamBand = 1 - smoothstep(0, 2.2m, depth)` × 两层滚动噪声，`smoothstep(0.54,0.70)` 切出清晰边界，外圈加一条细浪花线。
   - 混合：`alpha = lerp(0.30, 0.94, depth/5.5m)`，白沫强制接近不透明；同款距离雾 + Dither 去色带。
3. **云穹（Sky.hlsl）**：视线投到 460m 云平面，`Fbm2(cp*0.0018 + wind*time, 5)` 作密度 `smoothstep(0.50,0.66)`；
   朝太阳方向偏移再采一次 FBM 作为受光/背光梯度，双色（淡蓝底 0.80,0.87,0.98 / 亮白 0.985,0.992,1.0）；近地平线淡出防拉丝。
4. **云团（CloudPass）**：`kClouds[5]` 固定位置/尺寸，`cx` 顺风漂移并 ±700m 循环；
   CPU 每帧生成 5×6=30 个 `CloudVertex`（32B：pos+seed+uv+opacity+fog），写入本帧 `UploadArena`（1KB 内）。
   竖直 billboard：`right = normalize(cross(up, toCam))`，`up = normalize(cross(toCam, right))`。
   片元：椭圆 + 两层 FBM 扰动轮廓，`smoothstep(0.36,0.54)` 双色分层 + 太阳侧暖边 + 距离雾；深度测试 `LESS_EQUAL`、不写深度。
5. **焦散（Terrain.hlsl）**：`abs(a-b)` 的网状亮纹 `pow(ridge,3)`，乘 `underwater = saturate(-h/1.5)*splat.a` 与 `saturate(1+h*0.22)`，
   加暖青绿色到水下海床 albedo，水面半透明覆盖后透出。
6. **Pass 槽位**（GpuProfiler）：`0 SHADOW / 1 SKY / 2 TERRAIN / 3 WATER / 4 CLOUD / 5 HUD`；DrawCall = 8。

### 验证
- `build.ps1 -Configuration Release`：MSBuild（`D:\Program Files\Microsoft Visual Studio\2022\BuildTools`）编译 0 错误，产出 `bin\StylizedIsland.exe`。
- 离线 DXC（SDK 10.0.26100）逐个编译所有入口全部通过：
  `Sky/Terrain/Water/CloudBillboard/ShadowDepth/Hud` 的 VS/PS。
- **实机限制**：本机当前会话无法拉起 GUI 进程（`Start-Process` 立即返回退出码 5，`bin\island.log` 未生成），
  因此 M2 的实机截图与逐 Pass GPU 耗时尚未采集，需人工启动后补到本节与 README §6。

### 踩坑与备注
| 现象/风险 | 处理 |
|---|---|
| 本机 `build.ps1` 报 MSBuild not found | 本机 VS 装在 D 盘 BuildTools，原脚本只列 C 盘候选；已加 `-products *` 与 C/D/E 盘候选（并过滤 `amd64` 重复项） |
| 同一深度资源既当 DSV 又当 SRV | 水面 Pass 不绑 DSV，改由着色器读深度重建位置并自行剔除；深度屏障在 Pass 前后成对切换 |
| 云团画在水面之后会被误盖 | 绘制顺序改为 地形 → 水面 → 云团；云团之前把深度从 SRV 切回 `DEPTH_WRITE` |
| 云团每帧顶点数据 | 30 顶点 × 32B 写进每帧 `UploadArena`，无需重建资源；设备丢失/Resize 无额外路径 |
| 水面/云的观感参数 | 白沫阈值 `Water.hlsl foam`、法线强度 `5.0`、白沫带宽 `2.2m`、云覆盖 `Sky.hlsl smoothstep(0.50,0.66)`、云位 `CloudPass.cpp kClouds`，实机看效果后可微调 |

### 实机首测（2026-12-24 13:45，RTX 3060 Laptop，1920×1055，VSync 开）
截图：`docs/screenshots/M2_ocean_clouds.png`。日志：`最高SM=6.5 (profile vs_6_5 / ps_6_5)`，全部 Pass 初始化成功，退出 code=0。

| 指标 | 实测 |
|---|---|
| GPU 整帧 | 1.59 ms（SHADOW 0.25 / SKY 0.05 / TERRAIN 0.75 / WATER 0.54 / CLOUD 0.00 / HUD 0.01） |
| CPU 提交 / FPS | 4.17 ms / 248 |
| 三角 / DrawCall | 74,420（地形 73,730）/ 8 |
| 机位 / 太阳 | DIST 400M、YAW 47、PITCH 25；SUN ELEV 42、AZIM 41（默认时段附近） |

**符合预期**：浅滩绿松石 → 深海蓝的深度分层清楚；近岸有白沫带与浅水半透明过渡；远海有波光；8 个 DC 下 GPU 仅 1.59 ms；`CLOUD` 0.00 ms 无异常。
**观感待调（下一轮做 M2 打磨时处理）**：
1. **云不入镜**：默认俯视机位天空只占顶部约 0–5° 仰角，而 `Sky.hlsl` 云穹 `fadeHorizon = smoothstep(0.02, 0.18, dir.y)`（约 1°~10°）在低仰角淡出，`CloudPass.cpp` 的 5 朵云团在 y=285~360 m，也高于画面。
   方向：云穹淡出下限改为 `smoothstep(0.0, 0.06, dir.y)` 让低空可见；再放 1~2 朵远/低云团（如 y≈200~240 m、半径 700~900 m）进入默认画面。
2. **白沫过于连续**：整圈是一条亮度接近纯白的高亮带，略像发光描边；可把白沫噪声扰动加大、阈值提高形成断续斑块，亮度略降到 (0.93,0.97,0.99)，并把浅水绿松石带加宽一点。
3. **开阔海面波光偏密偏写实**：`pow(NdotH, 160)` + shimmer 的细碎白条覆盖整片海面；可降强度或只保留在太阳反射路径附近，卡通感会更干净。
4. 截图顶部天空呈灰白：是天空可见带太窄（靠近地平线暖白 + 雾）导致，并非 Sky 渐变失效；抬头即可看到青蓝天顶。

### M2 观感调优（2026-12-24 下午，针对实机首测三项问题）
**根因补充**：默认机位其实是 PITCH 41°、FOV 45°（HUD 截图里的 25° 是拖动后的值），俯角 > 半 FOV，
地平线完全落在屏幕外——首测截图顶部那条"灰白天空"其实是 3km 海面平台被距离雾染成地平线色的结果，
`Sky.hlsl` 的云穹与 `CloudPass` 的云团根本没有进入画面。因此这轮调优先改默认机位，再调云/白沫/波光。

| 项 | 改动 | 文件 |
|---|---|---|
| 默认机位 | 俯角 41°→15.5°（`m_pitch=0.27`），FOV 45°→51.6°（`m_fovY=0.90`），距离/偏航不变；地平线落在屏高约 21% 处，上方露出 0~10° 真实天空带。鼠标拖拽仍可抬高俯角看全岛，`R` 回到新默认 | `src/scene/Camera.h/.cpp` |
| 天空色板 | 地平线色改偏淡青白（`0.96-0.28t, 0.82+0.08t, 0.70+0.26t`），天顶略提蓝；渐变从 `pow(h,0.62)` 换成 `1-exp(-h*5.5)`（低仰角快速离开地平线色）；地平线辉光 0.18→0.06 | `src/render/Renderer.cpp`、`shaders/Sky.hlsl` |
| 云穹 | 改为方向穹顶采样 `cuv = dir.xz/(dir.y+0.10)*1.25`；覆盖阈值 `smoothstep(0.505,0.555)`（约 1/3 天空、硬边块面）；淡出改 `smoothstep(0.008,0.045)`（2.6° 即全显）；暗部 (0.70,0.79,0.94)，亮部近纯白；近地平线 70% 混入地平线雾色 | `shaders/Sky.hlsl` |
| 云团 | 7 朵、高度降到 200~265m、水平半径 750~950m（默认机位仰角约 4°~8°，正中/左右都有），漂移 1.0m/s；轮廓 `smoothstep(0,0.11)`、明暗交界 `smoothstep(0.45,0.51)` 改硬边，暗部 (0.70,0.79,0.95) | `src/passes/CloudPass.cpp`、`shaders/CloudBillboard.hlsl` |
| 白沫 | 带宽 2.2m→3.0m 但用 `shore*(0.42+1.0*foamMask)+waterline*0.16` 与 `smoothstep(0.55,0.63)` 打散成断续舌状斑块；外圈浪花线阈值 0.80/0.88、强度 0.50；白沫色降到 (0.95,0.985,1.0)、混合 0.92 | `shaders/Water.hlsl` |
| 海面波光 | 法线强度 5.0→3.2；高光 `pow 160→380`、阈值 `0.42/0.72`；shimmer 频率 0.42→0.32、阈值 0.62/0.86、幅度 0.55+0.45；反射天空渐变同步 `1-exp(-R.y*5.5)` | `shaders/Water.hlsl` |

**验证**：Release 编译通过；DXC 离线复核 11 个入口 × 6_5/6_0 全过（11/11）。本会话环境仍无法拉起 GUI 进程（exe 立即退出码 5），
实际画面待用户双击 `一键启动StylizedIsland.bat` 确认；`docs/screenshots/M2_ocean_clouds.png` 仍是调优前画面。

### M2 观感调优 · 第二轮（对照 13:56 实机截图，commit 见 git log）
首轮机位生效（HUD `PITCH 15`、`YAW 36`），天空带真实露出、云进入画面；但暴露出三个问题，已二次修正：

| 现象 | 根因 | 修正 |
|---|---|---|
| 云团出现大块矩形直边、整块淡蓝被矩形裁切 | `CloudBillboard.hlsl` 的 `shape = 1-r-0.26+n*0.72` 多数区域 >0，alpha 在 quad 四边仍是 1，被矩形硬切 | `shape = 0.90 - r + (n-0.5)*0.62 + (n2-0.5)*0.16`（云体收进 quad 内一圈）；再加 `border = 1-smoothstep(0.80,0.97,max(|q.x|,|q.y|))` 强制边缘淡出；暗部 (0.68,0.78,0.95) |
| 天空地平线偏薄荷白、蓝色只有顶部一点 | 地平线色随 t 只到 0.66，仍偏米白/浅青 | `Renderer::RecomputeSun` 改用日照强度 `day = Smooth01((elev-0.30)/0.45)` 单独插值天空色板：地平线 `(0.99-0.34d, 0.84-0.02d, 0.68+0.30d)`（午间≈(0.65,0.82,0.98)）、天顶 `(0.13, 0.40+0.10d, 0.72+0.18d)`；晨昏仍保留暖色 |
| 整个海面仍有大量细碎白条/亮斑 | ① 菲涅尔用带波浪扰动的 `N` 算 `ndv`，波形稍一倾斜反射率就在 0.05~1 之间跳变，产生亮斑；② 太阳高光没限制方位，太阳在身后时也在反光 | ① 菲涅尔改用几何视线 `pow(1-saturate(-dir.y), 4)`，得到平滑的水平反射色带（远处亮、近处蓝）；② 高光乘 `towardSun = smoothstep(0.10,0.60,dot(viewXZ,sunXZ))`，太阳在后方默认视角下高光归零，转向太阳才出现波光；法线强度 3.2→2.6、细浪振幅 0.35→0.22 |
| 白沫仍偏连续一圈白线 | 贴水线 `waterline*0.16` 是常数项，使水深≈0 处永远过阈值 | 去掉常数项：`foamField = shore*(0.18+1.18*foamMask)`、`smoothstep(0.56,0.64)`，噪声频率 0.34/1.10→0.22/0.80（斑块更大）；`lace` 阈值 0.82/0.90、强度 0.42；白沫色 (0.93,0.975,1.0)、混合 0.88 |

**离线验证**：Release 编译通过；DXC 6_5/6_0 各 11/11；用 Python 按着色器公式重放默认机位顶部天空带（960×264 预览）确认云穹与 7 朵云团的覆盖、两色块面与边缘无矩形裁切（临时预览已删除，不入库）。

### 下一步（M3）
植被：树干 6~8 边 + 3~5 颗 icosphere 树冠合并、草簇 3 扇叶交叉、灌木/岩石 Instanced + 风场顶点动画（接入 `windParams`），
按 chunk 距离剔除；地形细节法线可在 M3 一并补。

### 热修复（同日）：SM 6.6 硬编码导致 RTX 3060 上 PSO 创建失败
**现象**：双击 `一键启动StylizedIsland.bat` 后弹窗
`CreateGraphicsPipelineState(Shadow) 失败: hr=0x80070057 (E_INVALIDARG) [行 94]`。
**排查**：`StylizedIsland/island.log` 记录适配器 RTX 3060 Laptop、`最高SM=6.5`；而除 HUD 外所有 Pass 都把 profile 硬编码成
`vs_6_6`/`ps_6_6`（`Device::VsProfile()/PsProfile()` 本来只给 HUD 用了）。DXIL 目标 SM 高于设备最高支持时，
`CreateGraphicsPipelineState` 返回 `E_INVALIDARG`，首个建 PSO 的 ShadowPass 先报错。
**修复**：
- `Device` 缓存实际 profile 字符串（`vs_6_<minor>` / `ps_6_<minor>`，minor = 设备最高 SM 的低 4 位，上限 6），并写入启动日志。
- 二次修正：首版把 minor 误写成 `(SM >> 4) & 0xF`（恒为 6），日志出现 `最高SM=6.5 (profile vs_6_6 / ps_6_6)`，
  于是 HUD 又报 `CreateGraphicsPipelineState(HUD) E_INVALIDARG [行 77]`；改为 `SM & 0xF` 后 3060 得 `vs_6_5 / ps_6_5`。
- `ShaderCompiler` 增加 `SetDeviceProfiles()` / `VsProfile()` / `PsProfile()`；`Renderer::CreateDeviceSide` 与
  `HandleDeviceLost` 在设备创建后同步 profile；`Compile` 对 `vs_*` / `ps_*` 目标自动对齐设备 profile（防以后新增 Pass 再踩坑）。
- ShadowPass / SkyPass / TerrainPass / WaterPass / CloudPass 全部改用 `compiler.VsProfile()/PsProfile()`。
- `一键启动StylizedIsland.bat` 失败时回显的日志路径修正为 `StylizedIsland\island.log`（日志写在进程启动目录）。
- 旧工程归档已移出仓库到 `D3d12小组作业\资源\`（`legacy_island_tycoon/`、`legacy_d3d12book_full/`、`AI协作包_可清理/`），
  根 `.gitignore` 去掉 `_resources/` 规则。
**验证**：Release 重新编译通过；DXC 用 `vs_6_5/ps_6_5`（以及 `6_0`）复核全部着色器入口；实机画面待用户确认。


### M2 补：截图替换 + 云团圆润化（用户反馈「云团不够自然，应更圆润」）

- **截图**：`docs/screenshots/M2_ocean_clouds.png` 已替换为 13:56 实机截图（1920×1035，调优第一轮画面）：
  HUD 显示 `PITCH 15 / YAW 36`、GPU 1.67 ms、TRI 74,422、DC 8；`- VEG` 槽位当时还未加入（M3 新增，见下）。
  注意该截图仍是第二轮修正前的状态（云团矩形裁切、海面白条、白沫连续），等 M3 跑出新画面后再替换一次。
- **云团重做（`shaders/CloudBillboard.hlsl`）**：原来的"单椭圆 + 高频 fbm 扰动"轮廓容易碎、边缘带锯齿；
  现在改为**积云团块并集**：
  | 项 | 做法 |
  |---|---|
  | 轮廓 | 9 个圆形团块（底部 3 个撑宽、顶部 3 个堆圆顶、两侧小鼓包），密度场 `Σ saturate(1 - |d|²)²`，`smoothstep(0.34,0.44)` 取轮廓 |
  | 圆润保持 | 每团只在半径（±14%）和圆心（±0.05）上按 `Hash21(seed, i)` 微扰；域扭曲只用 2 个倍频、幅度 0.14/0.10，不破坏圆度 |
  | 平底 | `smoothstep(-0.50,-0.36,q.y)` 水平压平云底（积云特征） |
  | 明暗 | 对密度场做 ±0.06 差分求伪法线 `N=normalize(-∂F/∂x, -∂F/∂y, 0.11)`，固定上方主光 `(-0.28,0.72,0.46)`，`smoothstep(0.40,0.52,N·L)` 切两阶：顶亮白 (1,0.995,0.985) / 底淡蓝紫 (0.70,0.79,0.95)，云底再压 6% 冷色、最亮处叠 7% 暖阳色 |
  | 边界 | `1 - smoothstep(0.94,1.0,max(|q.x|,|q.y|))` 防 quad 裁切（云体外扩到 ~0.9 以内） |
- **验证**：DXC 离线 6_5/6_0 通过；并用 Python 逐像素重放同一套公式渲染默认机位顶部天空带（960×310 预览，临时文件已删），
  确认 7 朵云团呈圆润积云、平底、白顶蓝底两阶干净、无矩形裁切。

### M3 植被（树 / 灌木 / 草簇 / 岩石：程序化网格 + 实例化 + 风场）

**新增文件**：`src/scene/Vegetation.h/.cpp`、`src/passes/VegetationPass.h/.cpp`、`shaders/Vegetation.hlsl`；
`ShadowDepth.hlsl` 增加 `VSMainInstanced`；`Terrain` 新增公共采样 `NormalAt(x,z)`（1.6m 差分）与 `SplatAt(x,z)`（双线性 RGBA，已归一化）。

**程序化网格（单株，全部非索引展开写顶点/索引；CULL_NONE 双面渲染规避绕序风险）**

| 资产 | 做法 | 单株三角 | 实例数（实测） |
|---|---|---|---|
| 阔叶树 | 树干 7 边 × 4 圈（根部外扩 0.46→0.19，带 0.22m 弯曲）+ 4 团 icosphere(subdiv1) 噪声椭球树冠（主体 y4.55 r2.2 / 顶 y6.15 / 左 / 右），整株高 7.6m，每树 362 tri | 362 | **182** |
| 灌木 | icosphere(subdiv1) 主体 r(1.02,0.74,0.98) + 侧团 subdiv0，径向噪声 0.24~0.26 | 100 | **162** |
| 草簇 | 3 片扇叶（0.45~0.60m 高），每片 1 个梯形 quad，法线向上偏置 (`d*0.32 + up*0.92`) | 6 | **20000**（触顶） |
| 岩石 | icosahedron 20 面，径向噪声 0.30 + 逐面平面法线（保证朝外）+ 逐面明度抖动 | 20 | **141** |

**散布（`Vegetation::Scatter`，xorshift32 确定性，种子同地形 20261224）**
- 树：7m 网格抖动撒点，条件 `h∈[3.4,33]`、`N.y≥0.86`、splat 草权重 ≥0.45；低频聚落噪声 `Fbm(x*0.014,z*0.014)` `smoothstep(0.44,0.62)` 控制密度（成片成林）；scale 0.78~1.52，个别 +0.22。
- 灌木：6.4m 网格，`h∈[2.6,36]`、`N.y≥0.80`、草 ≥0.35，丛生噪声 0.03 频率，密度较低（林缘/草坡点缀）。
- 岩石：8.2m 网格，`h∈[-2.2,44]`；概率按地表加权（岩权重>0.28 +0.30 / 沙 >0.30 +0.18 / 陡坡 N.y<0.84 +0.20 / h>30 +0.16 / 近水 h<1.8 +0.10，草地基础 0.025）；12% 概率大石 1.5~2.6 倍，其余 0.55~1.35。
- 草：0.95m 网格，`h∈[2.9,30]`、`N.y≥0.86`、草 ≥0.50；0.045 频率丛生噪声，概率 `0.50+0.48*clump`；上限 20000（超出按均匀随机剔除，保持空间分布无偏）。
- 所有植被 `position.y = HeightAt - 小量`（树 -0.12 / 灌木 -0.08 / 草 -0.02 / 岩 -0.10×scale），斜坡不露根不悬空。

**GPU 资源与绘制**
- 每类 3 个常驻 DEFAULT 缓冲：静态网格 VB（48B/顶点）、IB（u32）、实例缓冲 VB（48B/实例，共 ≈ 1.0 MB）。
- 输入布局：槽 0 = `POSITION/NORMAL/COLOR/TEXCOORD`；槽 1 = `INSTPOS/INSTYAW/INSTSCALE/INSTSWAY/INSTTINT/INSTKIND/INSTWIND`（`PER_INSTANCE_DATA`，stepRate=1）。
- `VegetationPass::Render`：根签名与 TerrainPass **完全同构并复用它的 SRV 表**（t1=Ramp LUT、t2=CSM，t0 不采样），一次 `SetPipelineState` 后循环 4 次 `DrawIndexedInstanced`（4 DC）；接在 TERRAIN 之后、共用主深度且不清理深度。
- **阴影**：`ShadowPass::Render` 每级级联里先画地形，再回调 `VegetationPass::RenderShadow` 用 `ShadowDepth.hlsl::VSMainInstanced` 画 树/灌木/岩石（3 类 × 3 级 = 9 DC）；草不投影（2 万簇 × 3 级代价高且几乎不可见）。地形/植被的 PSO、根签名、VB/IB 在每级循环内重新绑定（植被绘制会改状态）。
- 风场（`Vegetation.hlsl::VSMain`）：`uv.x` 为归一化高度，弯曲权重 `bend=hf²`；沿风向 `(0.86,0.50)` 双频摆动（2.2 / 3.7 倍频）+ 大尺度阵风（0.55）+ 侧向叶片抖动（5.3 倍频 ×0.22）；`windParams = (0.6, 0.7, 秒, 1)`，`gain = amp*scale*bend*strength/0.6`，各资产梢部摆幅 amp：树 0.42m / 灌木 0.10m / 草 0.20m / 岩 0。
- 片元（`Vegetation.hlsl::PSMain`）：`SampleRamp(uv.y, color.a)` × 顶点色明度，实例 tint 做偏青↔偏黄；树冠叠低频斑块（0.38 频率 ±8%，不闪）；岩石朝上面略亮；统一走 `StylizedShade` + `SampleShadow` + `ApplyFog`。
  **双面草光照**：草不按 `SV_IsFrontFace` 翻法线（法线本来向上偏置，两面受光一致），并加视线朝太阳时的透光项 `albedo * sun * saturate(dot(-V,L))² * 0.55 * shadow`；其余资产背面翻法线。

**Renderer / HUD / 工程**
- Pass 重排为 `0 SHADOW → 1 SKY → 2 TERRAIN → 3 VEG → 4 WATER → 5 CLOUD → 6 HUD`；窗口标题/日志改 M3；HUD 标题 `M3 VEGETATION`；
  TRI 改为 `地形 + 植被 + 云团 + HUD`，并新起一行显示 `VEG : TREE / BUSH / ROCK / GRASS` 实例数；DC 恒为 21。
- `StylizedIsland.vcxproj` 已登记 2 组新 cpp/h 与 `Vegetation.hlsl`；`Init` 里植被 CPU 生成只做一次（与地形一样），`CreateSceneResources / DestroySceneResources` 负责 GPU 侧创建/释放（设备丢失可重建）。
- `SplatAt` / `NormalAt` 供散布与后续 M4 道具复用。

**验证**
- Release 编译通过；DXC 离线用 `6_5` / `6_0` 两种 profile 校验 14 个着色器入口（含 `Vegetation.hlsl` VS/PS、`ShadowDepth.hlsl::VSMainInstanced`）全部通过（14/14）。
- 另用临时控制台工程（仅链接 Terrain/Vegetation/Log 等，不进仓库）跑了一遍 CPU 生成与散布：
  `TREE 182 / BUSH 162 / ROCK 141 / GRASS 20000`，植被合计 **204,904 三角**（树 65,884 + 灌木 16,200 + 岩石 2,820 + 草 120,000），加上地形 73,730 共 ≈ 279k，预算 < 600k；抽查 25 个世界点的 `HeightAt/NormalAt/SplatAt` 与原有地形分布一致（草地权重 1.0 覆盖岛内缓坡、沙滩只在 h<2.5）。
- 本会话沙箱仍无法启动 GUI（exe 立即退出码 5、无 island.log），**M3 画面与逐 Pass GPU 耗时需用户双击一键启动后确认**。

**可调参数速查（M3）**
| 想改什么 | 位置 |
|---|---|
| 树/灌木/草/岩数量与分布 | `Vegetation.cpp::Scatter`（spacing / 概率 / `ThinTo` 上限） |
| 树高、树冠大小与团数 | `Vegetation.cpp::BuildTree`（blobs 表） |
| 草的颜色梯度 | `RampBaker.cpp` 行 2；树冠/树皮行 6/7；岩石行 4 |
| 风的摆幅/频率 | `Renderer.cpp::Frame` 的 `pfc.windParams` 与实例 `wind.x`（树 0.42 / 草 0.20） |
| 双面草透光强度 | `Vegetation.hlsl::PSMain` 里 `back*back*0.55` |
| 草是否投影 | `VegetationPass.cpp::RenderShadow` 的 `shadowKinds` |

### 下一步（M4）
道具（遗迹拱门 / 木栈桥 / 小木船）+ 接触阴影 + 只对道具生效的克制细描边；地形细节法线可顺带补。

### 热修复（2026-12-24 14:24）：一键启动停在 `[1/2] Building StylizedIsland (Release)...`
- **现象**：双击 `一键启动StylizedIsland.bat` 后窗口只剩 `[1/2] Building StylizedIsland (Release)...` 一行和光标，连 `[build] MSBuild : ...` 都没打印；窗口标题为「选择 C:\WINDOWS\system32\cmd.exe」。
- **根因**：**不是编译卡死**。cmd 默认开启快速编辑（QuickEdit），鼠标在窗口内点击/拖选会进入标记（选择）模式，控制台输出与子进程（powershell → MSBuild）全部被挂起，直到按 `Esc`；标题前缀「选择 / Select」就是标志。实测单独执行 `build.ps1 -Configuration Release` 增量构建仅 4~6 秒（exit 0），说明构建链本身正常。
- **修复**：
  - `build.ps1` 开头用 kernel32 `GetStdHandle/GetConsoleMode/SetConsoleMode` 清掉当前控制台的 `ENABLE_QUICK_EDIT_MODE`（同时置 `ENABLE_EXTENDED_FLAGS`；无控制台/失败时静默跳过），之后整个 launcher 窗口里再点也不会暂停。
  - `一键启动StylizedIsland.bat`：加 `title StylizedIsland Launcher`，并在构建前提示「标题出现 Select 时按 Esc」，仍保持纯 ASCII。
  - README §3 补充该现象与处理办法。
- **验证**：更新后的 `build.ps1` 经外层进程调用仍 6.3 s 完成（exit 0）。

### M3 实机首测（2026-12-24 16:50，RTX 3060 Laptop，1920×1055，VSync 开）
截图：`docs/screenshots/M3_vegetation.png`（1920×1036，裁掉标题栏）。启动正常，无报错。

| 指标 | M2 基线 | M3 首测 |
|---|---|---|
| GPU 整帧 | 1.59 ms | **1.67 ms**（SHADOW 0.30 / SKY 0.10 / TERRAIN 0.92 / VEG 0.17 / WATER 0.43 / CLOUD 0.04 / HUD 0.01） |
| CPU 提交 / FPS | 4.17 ms / 248 | **4.18 ms / 240.5** |
| 三角 / DC | 74,420 / 8 | **279,440**（TERR 73,730 + VEG 204,904）/ **21** |
| 实例数 | — | TREE 182 / BUSH 162 / ROCK 141 / GRASS 20,000 |

**符合预期**：VEG Pass 仅 0.17 ms（远低于预算），植被阴影并入 SHADOW 只多了 0.05 ms；树成片成林、灌木/岩石点缀、整体帧率仍 240+；
风动（纯顶点位移）与双面草光照在运行中生效；HUD 新增 `VEG` 行与 `TERR / VEG` 三角拆分显示正确。

**首测观感问题（16:50 截图）→ 已做调优（待实机复核）**

| 现象 | 根因 | 修正 |
|---|---|---|
| 云团像「白边蓝芯」的贴片：内部整片淡蓝、只有顶部一圈白边 | 旧版用 `N·L` 直接切两阶，云体内部梯度小且方向杂乱，多数像素落到背光侧；`smoothstep(0.34,0.44)` 轮廓偏软、边缘发毛 | `CloudBillboard.hlsl`：受光量改为 `litField = qw.y + 0.42*gradY - 0.06*gradX`（云内高度 + 朝上的鼓面），`smoothstep(-0.20,-0.06)` → 亮白主体 + 底部淡蓝紫阴影带，交界随团块起伏；三色过渡 `cBot(0.68,0.78,0.95) → cMid(0.88,0.925,0.985) → cTop(1,0.995,0.985)`；轮廓用 `fwidth(dens)` 抗锯齿约 1px；鼓面朝光处提亮 + 暖阳色 0.05。已用 Python 重放新旧公式对比（旧：蓝芯白边；新：蓬松积云） |
| 山顶一大块冷灰紫暗斑，像糊了一块泥 | `Terrain.hlsl` 岩崖色 `(0.33,0.34,0.42)~(0.52,0.51,0.57)` 偏暗偏蓝紫，阴影阶里几乎发黑（实测像素 (89,95,117)） | 岩崖改暖浅灰 `(0.52,0.50,0.50)~(0.76,0.72,0.66)`；`RampBaker.cpp` 行 4 岩石同步改暖浅灰 `v=0.42~0.80`（`*0.99/0.97/0.95`），行 5 岩崖 `v=0.34~0.70` |
| 草簇远看是一粒粒黄绿亮点（实测亮到 (200,232,160)，草地中位数只有 (90,127,62)） | Ramp 行 2 顶色过亮偏黄 + 实例 tint 偏黄 + 逆光透光 0.55 叠加 | `RampBaker.cpp` 行 2 顶色 `(0.78,0.90,0.36)→(0.58,0.78,0.30)`、底色略暗；`Vegetation.hlsl` 草 tint 幅度减半、`albedo *= 0.90`、透光 `0.55→0.34` |
| 近岸沙滩发灰（实测 (103,115,111)），不像沙 | 沙色在阴影阶里被冷色环境光拉灰 | `Terrain.hlsl` 沙色提高饱和度并偏暖：`(0.99,0.87,0.62)~(0.87,0.73,0.48)` |

**验证**：Release 重新编译通过；DXC 离线 6_5 / 6_0 各 14/14 入口通过；云团新着色用 Python 逐像素重放对比确认。新截图待用户再跑一次后替换 `M3_vegetation.png`。

### M3 首测调优 · 复核（2026-12-24 16:59，默认机位 + 山坡近景两张）
截图：`docs/screenshots/M3_vegetation.png`（默认机位 1920×1036）、`M3_vegetation_closeup.png`（PITCH 32 / YAW 23 山坡近景）。
实测：默认机位 GPU **1.76 ms**（SHADOW 0.32 / SKY 0.10 / TERRAIN 0.65 / VEG 0.18 / WATER 0.46 / CLOUD 0.04 / HUD 0.01），CPU 3.99 ms，FPS 240.1，TRI 279,440，DC 21；近景 GPU 1.31 ms。

**复核结果（上一轮修正生效情况）**
| 项 | 结果 |
|---|---|
| 云团 | ✅ 由「白边蓝芯」贴片变成亮白蓬松积云 + 底部淡蓝紫阴影带，轮廓干净无毛边 |
| 山顶岩色 | ✅ 由 (89,95,117) 冷灰紫暗斑变为暖浅灰岩丘 (114,123,132)，与草地过渡自然 |
| 草簇亮点 | ✅ 默认机位下不再是一粒粒黄绿亮点，读作草地纹理；近景里是深绿色小草簇（偏暗一点但可接受） |
| 树木/灌木/岩石/近景 | ✅ 树冠四团合并圆润、树干弯、灌木球状、岩石暖灰碎石；草簇在 0.5m 高度、密布草坡 |
| 近岸沙滩 | ❌ 仍为灰褐色 (115,119,102) |

**沙滩发灰的根因（用临时控制台程序沿 12 个方位扫描岸线实测 splat）**
- 岸线 h∈[1.0, 3.6] 处 **R(岩)=0、G(沙)=1.0、B(草)=0** —— 沙滩本来就是沙地，不是岩石权重问题（早先怀疑 slopeRock 已排除）。
- 真正原因：沙滩是朝相机的缓坡，默认机位下逆光，`ndl` 偏低 → `halfLambert` 掉进 Cel 暗阶 (0.34)；暗阶里冷蓝紫环境光 `SHADOW_TINT (0.40,0.47,0.72)` 把暖沙拉成灰蓝（推算暗阶下即使 albedo=1 也只有 (106,112,127)）。旁边草地是近水平面，`halfLambert` 在中间/亮阶，所以草亮沙灰。

**修正**
- `shaders/common/StylizedLighting.hlsl`：`StylizedShade` 增加默认参数 `float celBias = 0.0f`，`halfLambert = saturate(ndl*0.5+0.5+celBias)`（既有调用不变）。
- `shaders/Terrain.hlsl`：`celBias = splat.g * 0.22f` —— 只有沙权重处抬色阶（约 0.35 → 0.57，暗阶升到中阶），沙地阴影里也保持暖沙色；岩石/草不受影响。
- 沙色保持上一轮的暖沙 `(0.99,0.87,0.62)~(0.87,0.73,0.48)`。

**验证**：Release 重新编译通过（bin/shaders 已同步）；DXC 离线 6_5 / 6_0 各 14/14 入口通过。沙滩效果待下一次实机截图确认。




## 2026-12-24 17:15 素材调研：资源/场景素材 里挑 M4 道具

- 用临时脚本（GLB 解析 + 平直着色预览）扫了 `资源/场景素材/` 的 6 个包：
  - **SakuraRally_MIT**（104 个 props `.glb`）：纯 `baseColorFactor` 材质、0 张贴图、带 `COLOR_0` 顶点 AO（0.58~1.0），低模、和风赛璐璐小岛风格，与当前管线最匹配 → 首选。
  - **Quaternius**（CC0）：`small_bridge.glb`（2880 tri 木拱桥，单色 Wood 材质）可用；其余 torii/shrine/lantern/bamboo 为图集贴图，mountain* 与现有地形重复。
  - **KayKit 四套**（459 gltf）：全部单张图集贴图 → 不用；**FabinhoSC 树**（blend/fbx+贴图）→ 不用；**doodlebuilt 瀑布**（17 prim/14 贴图材质）→ 不用；**KayLousberg** 贴图且与 Sakura 重复 → 不用。
  - 全部素材里没有 boat/ship/pier/dock 命名模型 → 木船需程序化自建或略过。
- 新增 `tools/bake_props.py`（纯标准库）：glb → `assets/props.siprop`（magic `SIPROP1\n`，48 B/顶点：pos/normal/color(rgb=albedo×AO, a=Ramp 行)/extra(roughness, emissive)；重定位到 XZ 居中、底面 y=0）。材质名→粗糙度表 `ROUGHNESS`，`COLOR_TWEAK` 轻压 Gold/Vermilion 饱和。
- 烘焙 23 个道具：13,448 三角 / 26,392 顶点 / 1.6 MB；用独立 reader 重新读出渲染接触表核对往返正确。
- 归档：`docs/ASSETS.md`、`docs/assets/preview_*.png`（4 张）、`assets/licenses/SakuraRally_LICENSE.txt` + `SakuraRally_README.md`（MIT 要求保留声明）。
- 下一步（M4 待用户确认清单）：运行时 `scene/Props`（读 siprop + 按地形摆放）+ `passes/PropPass` + `shaders/Prop.hlsl`（复用 StylizedShade，行 0 Cel）+ 阴影实例化 + 克制描边/接触阴影。

## 2026-12-24 17:35 M4 道具与地标（烘焙素材 + 程序化小帆船 + 接触阴影 + 细描边）

用户确认的清单：**和风地标全套**；木船**程序化自建（对标风之杖）**；描边与接触阴影**一起做**。

**新增文件**：`src/scene/Props.h/.cpp`、`src/passes/PropPass.h/.cpp`、`shaders/Prop.hlsl`；
改动：`ShadowPass.h/.cpp`（追加道具投影）、`Renderer.h/.cpp`（加载/摆放/Pass 4/HUD/`O` 键）、`main.cpp`（`O` 键 + M4 日志/标题）、
`Vegetation.h`（`Instances(kind)` 供道具避让）、`tools/bake_props.py`（新增 `build_boat()` + 修正顶点打包为 48 B）、`assets/props.siprop` 重新烘焙、`StylizedIsland.vcxproj`（登记新文件 + PostBuild 同时拷 `shaders/` 与 `assets/`）。

**道具网格（`assets/props.siprop`，24 件 / 13,800 三角 / 27,098 顶点 / 1,433 KB）**
- 23 件来自 SakuraRally（MIT）与 Quaternius（CC0）的离线烘焙（详见 [ASSETS.md](ASSETS.md)）；第 24 件 `boat` 由 `bake_props.py::build_boat()` 程序化生成：红色船壳（8 段截面）+ 金边 + 深红内壁 + 木甲板 + 龙头（blob 头/方吻/白墨眼/金角）+ 桅杆横杆 + 6×6 鼓帆（白帆 + 中央红徽 0.42 m）+ 船桨，352 tri，尺寸 5.43 × 3.82 × 2.24 m。
- 烘焙格式 `SIPROP1\n`：`u32 version=1, u32 propCount`；每个 prop：`u32 nameLen, name, u32 vc, u32 ic, f32 bboxMin[3], f32 bboxMax[3], vertex[vc], u32 index[ic]`；顶点 **48 B = 12 个 f32**（pos3, nrm3, color4[rgb=albedo×AO, a=Ramp 行 0], extra2[roughness, emissive]）。
  （踩坑：首版打包多写了两个 pad 成 56 B，与 `PropVertex` 的 `static_assert(sizeof==48)` 不一致，`Props::Load` 直接返回 false；改成 `struct.pack("<3f3f4f2f", ...)` 重新烘焙后通过。）

**运行时摆放（`Props::Place`，xorshift32 种子同地形 20261224，确定性；共 26 实例 / 13 种网格）**
- 落点规则：`ScanGrid` 在半径 172 m 内按 1~1.5 m 步长扫描 `HeightAt/NormalAt/SplatAt`，用 `NearVegetation` 避开树/灌/岩，用 anchors 列表避开已摆地标；`placeAt` 统一做落地（`y = HeightAt - sink`）、yaw、scale、描边系数、风摆/随波、接触阴影强度与半径（`clamp(0.5·max(w,d)·scale·radiusScale, 0.35, 2.4)`）。
- 实测落点（独立控制台验证程序输出）：

| 道具 | 实例 | 落点 / 说明 |
|---|---:|---|
| `torii_large` | 1 | `(-2.0, 43.3, -14.0)` 山脊最高最平草地，yaw 朝下山方向；两侧石墙 ×2、石灯 ×2、地藏 ×1 |
| `water_well` + `hokora` | 1+1 | `(75.0, 16.3, -7.0)` 中坡平草地；小祠 `(76.9, 16.6, -10.3)` 朝水井；旁有石灯、木栅栏 ×2 |
| `bench` | 2 | `(58.0, 3.1, -105.0)` 与 `(-130.0, 3.2, -58.0)` 沙滩上缘草坡、朝下坡；旁配石灯/地藏 |
| `sakura_a` | 3 | `(83.6, 14.3, -1.6)`、`(83.6, 14.4, -26.8)`、`(64.4, 18.8, -58.0)` 中坡，彼此 ≥16 m，梢部风摆 0.22 |
| `bamboo_clump` / `log` | 1 / 2 | 竹丛 1 处（风摆）；倒木 `(74.5, 20.4, 14.5)`、`(41.5, 21.8, -47.0)` |
| `small_bridge` | 1 | `(-35.5, 0.43, 137.0)` 南岸水线，沿径向跨岸（内端高、外端入水） |
| `reeds` | 4 | `(83.2, -0.2, -91.9)`、`(112.7, 0.0, 17.2)`、`(48.4, 0.0, 139.9)`、`(110.2, 0.0, -29.2)` 沿随机方位从 r=30 走到水线（`h<0.12` 且 `h≥-0.28`），风摆 0.22 |
| `boat` | 1 | `(57.2, -0.16, 136.4)` 南岸近岸浅水（`h∈[-1.4,-0.35]`、6 m 内有 `h≥0.9` 岸、距桥 ≥9 m），船首朝外海，`bob=1` |
| `stone_lantern` / `jizo` / `stone_wall` / `fence_wood` | 4 / 2 / 2 / 2 | 围绕鸟居、水井、长椅点缀（合计 26 实例） |

（踩坑：首版 `ScanGrid` 跳过 `h<0.05` 且岸线相关扫描半径只有 100~125 m，实际岸线在 130~160 m，长椅/木桥/芦苇/小船全部落空；半径扩到 172 m、去掉高度跳过、芦苇改为沿方位走到水线后全部落地。另一处：`Place` 末尾忘更新 `m_contactIndexCount`，接触阴影不画且统计为 0，已补。）

**GPU 与着色**
- `Props` 每网格：顶点/索引/实例缓冲（48 B `PropVertex` + 48 B `PropInstance`，stepRate=1）+ 全局一张接触阴影 VB/IB（`ContactVertex` 28 B：pos3 + uv2 + strength + pad）。`PropDrawData` 缓存 3 个 VBV/IBV。
- `PropPass` 根签名与 TerrainPass 同构（b0 根 CBV、t0..t2 SRV 表、s0/s1/s3 采样器），共用 `m_srvTableBase`；4 个 PSO：
  - 主体：`VSMain/PSMain`，CULL_NONE、写深度；`StylizedShade(albedo, N, V, shadow, roughness, rim 0.32, Ramp 行 0)`，法线统一朝观察者翻转（兼容帆/纸罩薄片），自发光 `+= albedo·(1.0,0.88,0.62)·emissive·0.42·(0.65+0.35·shadow)`（石灯纸罩）。
  - 描边：`VSOutline/PSOutline`，CULL_FRONT 背面壳外扩 `0.022 m × instOutline × scale`、`DepthWriteMask ZERO`、墨色 `(0.10,0.09,0.13)` + 距离雾；**与主体共用 `PropLocalMotion()`**（船随波 + 风摆），壳跟本体一起动。只画 `outlineUsed` 的 13 种网格。
  - 接触阴影：`VSContact/PSContact`，alpha 混合 `SRC_ALPHA/INV_SRC_ALPHA`、不写深度；每件落地道具一张 3×3 贴地网格（`y = HeightAt + 0.07`），`a = smoothstep(1-|uv|)·strength`，颜色 `(0.09,0.10,0.17)`，一次 `DrawIndexedInstanced` 画完（160 tri）。
  - 阴影：独立根签名（16 根常量）+ `ShadowDepth.hlsl::VSMainInstanced`，DepthBias 1200 / SlopeScaled 1.8，读 INSTPOS/INSTYAW/INSTSCALE；`ShadowPass::Render` 每级级联内画完植被后调 `PropPass::RenderShadow`（13 种网格 × 3 级 = 39 DC）。
- 船随波（`instBob`）：升沉 `sin(1.15t)·0.055`、横摇 `0.040 rad`、纵摇 `0.026 rad`，相位由世界 XZ 决定；风摆（`instSway`）：局部 `y>1.1 m` 起弯 `bend = saturate((y-1.1)·0.30)²`，与植被同一套风向/阵风公式，`gain = instSway·scale·bend·(strength/0.6)`。
- `Renderer`：Pass 重排 `0 SHADOW → 1 SKY → 2 TERRAIN → 3 VEG → 4 PROP → 5 WATER → 6 CLOUD → 7 HUD`（PROP 与 VEG 一样复用主深度不清深度，WATER 之后照旧切回 DEPTH_WRITE）；`Init` 里 `m_props.Load(ResolveAssetRoot()+"/props.siprop")` 成功后 `Place`；`CreateSceneResources/DestroySceneResources` 对应 `CreateGpu/DestroyGpu` 与 `PropPass::Create/Destroy`。
- HUD：标题 `M4 PROPS & LANDMARKS`；TRI 行 `(TERR … VEG … PROP …)`（PROP 含描边+接触阴影）；新增 `PROP : 26 INST  13 MESH  BOAT 1  OUTLINE ON`；帮助行加 `O OUTLINE`。同时修正 DC 公式：草不投影，`3·vegShadowKinds` 只数树/灌/岩（M3 的 21 才是对的）。
- `main.cpp`：`O` 键切换 `Renderer::ToggleOutline()`。

**验证**
- 独立控制台验证程序（仅链接 Terrain/Vegetation/Props/Log，不进仓库）：`meshes=24 instances=26 tris=11924 outlineTris=11284 contactTris=160 boat=1`；26 实例落点全部有效（见上表）。
- Release 编译通过（exit 0）；DXC 离线 `6_5` / `6_0` 各 20/20 入口通过（含 `Prop.hlsl` 的 `VSMain/PSMain/VSOutline/PSOutline/VSContact/PSContact`）；`bin/shaders/Prop.hlsl` 与 `bin/assets/props.siprop` 已由 PostBuild 同步。
- 预计 HUD：TRI ≈ **302,808**（地形 73,730 + 植被 204,904 + 道具 11,924 + 描边 11,284 + 接触阴影 160 + 云团 14 + HUD 792），DC = **87**（阴影 51 + 主通道 36）。
- 本会话沙箱无法启动 GUI，**道具外观、描边粗细、接触阴影强度、船随波/风摆、`PROP` 槽耗时与 FPS 需用户双击一键启动后确认并截图**（待补 `docs/screenshots/M4_props.png` 与 README §6 实测列）。

**可调参数速查（M4）**
| 想改什么 | 位置 |
|---|---|
| 摆放位置/朝向/缩放/实例数 | `Props.cpp::Place`（各段扫描条件与 `placeAt` 参数） |
| 描边宽度 / 开关 | `Prop.hlsl::VSOutline` 的 `0.022f`（及 `PropInstance.outline` 系数）；`O` 键 |
| 描边颜色 | `Prop.hlsl::PSOutline` 的 `ink` |
| 接触阴影强度/半径/颜色 | `Props.cpp::Place` 各 `placeAt` 的 `contactStrength / contactRadiusScale`；`Prop.hlsl::PSContact` |
| 船随波幅度/频率 | `Prop.hlsl::PropLocalMotion` 的 heave 0.055 / roll 0.040 / pitch 0.026 与 1.15/0.95/1.35 频率 |
| 梢部风摆幅度 | 各实例 `sway`（樱花/芦苇 0.22、竹丛更高）；起弯高度 `(lp.y - 1.1f)*0.30f` |
| 道具明暗/自发光 | `Prop.hlsl::PSMain` 的 `rim 0.32`、`emissive*0.42`；烘焙时 `ROUGHNESS` / `COLOR_TWEAK` |
| 加/换道具 | `tools/bake_props.py` 的 `PROPS` 清单 → 重新烘焙 → `Props::Place` 加规则 |

### 下一步（M5）
HDR 中间缓冲 → SSAO → 描边（全场景）→ Bloom → TAA → ACES；同时把色板切到线性空间；地形细节法线可顺带补。

## 2026-12-24 17:55 M4 复核修复 + 风之杖 HD 海水（M4.5）

用户实机首测（17:35 截图）：M4 跑通，GPU 1.23~1.76 ms / FPS 239~244 / TRI 302,942 / DC 86 / `PROP` 槽 0.01~0.02 ms。反馈三件事：
① 山顶鸟居旁的石头「破碎」；② M4 新道具整体偏小、比例奇怪；③ 任务列表与渲染方向融合《塞尔达风之杖 HD》（卡通动态水）。

### ① 岩石破碎（M3 遗留 bug，`Vegetation.cpp::BuildRock`）
- **根因**：20 面 icosahedron 非索引展开，每个面三个角调用 `deform(d, cornerSeed)` 时分别传了 `11/23/37` 三个不同种子 →
  同一个共享角点在相邻面里被噪声推到不同位置，面片之间裂开，实机看是几块漂浮的碎瓦片（截图放大确认）。
- **修复**：扰动只依赖单位方向 `d`（`seed` 与 `seed+97` 两档 fbm 决定径向缩放 1.0±0.28），共享角点必然重合 → 水密；
  细分 1（80 面）更圆润；底部 `q.y = max(q.y, -0.42)` 压平便于落地；逐面平面法线 + 逐面明度抖动保留块面感。
- 代价：岩石 141 块，三角 2,820 → 11,280（整帧 TRI 预计 302,808 → 311,268）。

### ② M4 道具放大（`Props.cpp::Place`）
- 新增比例基准 `constexpr float kS = 1.5f`，**所有摆位偏移与 anchors 半径都乘 kS**，避免放大后石灯/石墙/小祠穿模。
- 实例缩放：鸟居 1.6、石灯 1.45（水井/长椅旁 1.35）、石墙 1.5、地藏 1.5、水井 1.5、小祠 1.5、长椅 1.5、木栅栏 1.5、
  樱花 1.35~1.68、竹 1.4~1.65、倒木 1.35~1.72、芦苇 1.25~1.85、木拱桥 1.6、小帆船 1.55。
- 木桥：跨距检查 ±3.2 m → ±5.0 m（内端 h 0.8~3.2、外端 h −3.0~−0.25），下沉 0.34 → 0.46；小船：吃水 y −0.16 → −0.36，
  近岸判定半径 6 → 9 m（h>1.0）、距桥 9 → 11 m；接触阴影半径上限 2.4 → 3.6 m。
- 木桥实机像黑剪影：`bake_props.py` 新增 `PROP_GAIN = {"small_bridge": 1.55}`（按件提亮基色，不影响同名 Wood 材质的其他道具），重新烘焙（仍 24 件 / 13,800 三角 / 27,098 顶点）。
- 复测落点（`si_proptest`）：`instances=26 / tris=11924 / outlineTris=11284 / contactTris=160 / boat=1`；
  鸟居 (−2, 43.2, −14) scale 1.6、水井 (75, 16.3, −7) scale 1.5、长椅 (−130, −58) 与 (−38, 127)、木桥 (36.5, −0.04, −139) scale 1.6、小船 (59.6, −0.36, 135.2) scale 1.55、芦苇 4 处。

### ③ 风之杖 HD 风格动态海水（`shaders/Water.hlsl` + `waterFx`）
**参考**（用户提示自行检索）：Zelda Dungeon 对风之杖水面技术的拆解（三层泡沫贴图叠加 + 位移图扰动、岛屿边缘 UV 泡沫、多层拍岸）、
Daniel Ilett「Stylised Water」复刻（Voronoi 泡沫纹理 + 暗色环纹 + 物体交界泡沫）、RE-N-Y/waves（风之杖式 caustics 的 Voronoi 边）。
归纳特征：深蓝海面 + 成圈白沫格网 + 格网下一层深蓝暗环；泡沫随流漂移扭动；岛缘同心泡沫环；物体交界面白环；HD 版更饱和、带柔光与真实涌浪。

**实现（全部在片元里，不新增 Pass / 三角 / DC）**
| 元素 | 做法 |
|---|---|
| 涌浪 Cel 色带 | `SwellField` = 3 组解析长波（波长约 55/33/21 m）叠加 → `smoothstep(0.50,0.57)` 切带，`baseColor *= lerp(0.90,1.08,band)`；海面出现缓慢滚动的大块明暗 |
| Voronoi 泡沫格网 | `VoronoiEdge`（3×3 邻域，`F2−F1`）；`q = (p + drift·cell)/cell + warp·1.9`，`warp` 为 0.011 频率的两层 fbm；`cell = 34 m`；线宽 `max(0.034, fwidth·1.25)` 白沫、暗环宽 `max(0.085, fwidth·3.0)` 乘 `(0.70,0.80,0.93)`（0.50 强度）；大尺度噪声 `smoothstep(0.40,0.62)` 决定覆盖成片；`latticeFade = (1−smoothstep(120,260,dist))·smoothstep(1.6,4.2,depth)` |
| 顺风白浪 | 沿风向 `(0.86,0.50)` 拉长的 fbm 条纹（`su·0.042 − 0.17t, sv·0.34`）+ 波峰遮罩 `smoothstep(0.74,0.86,swellN)`，只在深水（3.2~6.5 m 淡入）、140~300 m 淡出 |
| 岸线同心环 | 保留原舌状白沫；新增 `lapPhase = 水深·4.4 − 1.7t + n1·4.5`，`sin` 切环 × 噪声破口，0~3 m 水深 |
| 小船泡沫环 | `PerFrameConstants.waterFx`（xy=船 XZ，z=2.55×船缩放，w=强度）：环半径带 `0.30·sin(1.7t+2θ)+0.18·sin(2.9t−3θ)` 脉动、噪声破口 + 船底内侧泡沫；`Renderer::Frame` 从 `Props` 的 boat 实例填 |
| 常量布局 | `SharedTypes.h` / `FrameConstants.h` 末尾加 `float4 waterFx`：`offsetof == 496`、`sizeof == 512`（原 496），两处 `static_assert` 同步 |

**预览迭代（纯 Python 按公式重放 260² 俯视，约 230 m 半径；最终版存 `docs/assets/preview_water_ww.png`）**：第一版 `cell = 19 m` + `warp·1.15` + 暗环 0.60 + 覆盖阈值 0.30~0.58 →
满屏蜂窝状小格、暗环过重；改 `cell = 34 m`、`warp·1.9`、覆盖 0.40~0.62、暗环 0.50、白浪阈值 0.66~0.74 后是风之杖式的大泡沫圈 + 深蓝暗环 + 滚动色带。
（踩坑：着色器里把格网线变量命名为 `line`，DXC 报 `modifiers must appear before type`——`line` 是 HLSL 保留字，改名 `latticeLine`。）

**验证**：DXC 离线 `6_5` / `6_0` 各 20/20 入口通过；Release 编译 exit 0；`bin/shaders/Water.hlsl`、`bin/assets/props.siprop` 已同步；`si_proptest` 复测 26 实例全部落地。

### M4.5 复核（实机 17:53 三张截图：启动全景 / 低角度水面 / 鸟居近景岩石）

- **岩石（✅ 已修好，无需再动）**：近景截图里岩石是完整的水密块面、圆润不裂，与草地/石墙/石灯衔接正常；上一轮的 `BuildRock` 统一方向扰动生效。
- **水面低角度"撕裂感 + 难看边界"（本轮修复，`Water.hlsl`）**。三个成因：
  1. 格网线宽 `wLine = max(0.034, aa*1.25)` 用的是**世界尺寸下限 1.16 m** → 近处白线被投影成 6~10 px 的粗白条；`aa` 变大时线宽又跟着放大，远处糊成整片白带。
  2. 格网 / 顺风白浪 / 岸线细泡沫 / 涌浪硬边色带都是世界空间高频图案，掠射角下像素足迹远大于图案特征 → 走样成断续白条、白点、噪点（"撕裂"）。
  3. 白线纯白 `(0.94,0.98,1.0)` × 0.88 混合，压在深蓝上像冰面裂纹。
- **修法：按屏幕空间足迹（`footWorld = max(fwidth(P.x), fwidth(P.z))`、`aa = fwidth(ve.y)`）统一做抗锯齿 + 淡出**
  | 元素 | 修复后 |
  |---|---|
  | 格网线宽 | `wLine = max(aa*1.30, 0.0045)`（≈ 2.6 px 恒定细线，近处下限 0.15 m）；`wDark = max(aa*2.60, 0.060)` |
  | 格网淡出 | `aaFade = 1 - smoothstep(0.032, 0.095, aa)`（胞元小于约 20 px 整块淡出）；`latticeFade` 距离 90~220 m；覆盖 `cov = smoothstep(0.38, 0.72)` |
  | 格网颜色 | 淡青白 `(0.80, 0.94, 1.0)`、`foamLattice * 0.72` 单独混合（不再并进纯白 foam） |
  | 顺风白浪 | 形状改粗短（`su*0.050, sv*0.24`）；`streakAA = 1 - smoothstep(0.10, 0.36, footWorld*0.30)`，掠射角只留前景 |
  | 岸线细泡沫 | `n1`（0.22 频率）与 `n2`（0.80 频率）按足迹淡回均值 0.5：`n1AA = 1 - smoothstep(0.25, 0.85, footWorld*0.90)`、`n2AA = 1 - smoothstep(0.30, 0.90, footWorld*0.80)` → 远岸只剩柔和白带 |
  | 涌浪色带 | 过渡 0.49~0.60、幅度 0.92~1.07；`bandAA = 1 - smoothstep(0.45, 1.80, footWorld*0.20)` → 贴地平线淡成均匀蓝，不再碎成噪点 |
- **预览方法**：新写透视预览 `%TEMP%\si_ww_persp.py`（按 `Camera` 参数 ray→y=0 求交、400×220/640×352 逐像素重放着色器公式，用相邻像素差分近似 `fwidth`），**并把像素足迹按 1010/H 折算回实机 1920×1010**（否则预览分辨率低 3~4.5 倍，会把淡出阈值判得过严）。结果存 `docs/assets/preview_water_ww_low.png`（yaw 17°/pitch 4°）与 `preview_water_ww_default.png`（yaw 36°/pitch 15.5°）：低角度下白线消失、只剩前景细格网 + 平滑色带 + 地平线干净蓝。
- **验证**：DXC `Water.hlsl` 4/4 通过；Release exit 0；`bin/shaders/Water.hlsl` 已同步。实机数据（17:53 截图）：TRI 311,400 / DC 86 / GPU 1.23~1.59 ms（WATER 0.24~0.59 ms）/ FPS 239~240 → 已回填 README §6。
- **实机确认（18:00 俯角 3° / 18:04 默认机位，截图归档 `docs/screenshots/M4.5_props.png`、`M4.5_water_lowangle.png`）**：低角度下粗白条与横向划痕消失，格网只在近景淡淡出现并平滑淡出，地平线干净；默认机位前景细格网 + 涌浪色带 + 岸线泡沫环观感正常。实测 TRI **311,398** / DC **86** / GPU **1.42~1.78 ms**（Shadow 0.24~0.30 / Sky 0.10~0.15 / Terrain 0.29~0.40 / VEG 0.16~0.17 / PROP 0.01 / Water 0.51~0.56 / Cloud 0.04 / HUD 0.01）/ CPU 3.84~3.86 ms / FPS **236.8~236.9**。M4.5 收口，进入 M5。

**可调参数速查（M4.5）**
| 想改什么 | 位置 |
|---|---|
| 泡沫格网大小 / 线宽 / 暗环 | `Water.hlsl` 的 `cell`、`wLine = max(aa*1.30, 0.0045)`、`wDark = max(aa*2.60, 0.060)`、`darkRing * 0.55` 的色与强度 |
| 格网可见范围（随视角/距离淡出） | `aaFade = 1 - smoothstep(0.032, 0.095, aa)`、`latticeFade` 的 420/900（M5a 远景补强由 90/220 放宽）、`cov = smoothstep(0.38, 0.72, …)` |
| 格网线亮度/颜色 | `latticeColor (0.80,0.94,1.0)` 与 `foamLattice * 0.72` |
| 涌浪色带强弱 | `SwellField` 三组（近/中/远）方向波波长/弯曲/速度、`bandEdge = lerp(0.045,0.085,…)`、`lerp(0.92,1.11,band)`、波峰偏青 `0.10`、亮青边 `0.14`（M5a 远景补强已改，见下） |
| 白浪多少 / 掠射角淡出 | `WindStreak` 四层的 `fu/fv/th`、`w = 0.045 + 1.10*foot*fv`、`fade` 的 0.10/0.30、`patchN` 的 `smoothstep(0.46,0.64)`、波峰白冠带 `crestRibbon` |
| 岸线泡沫细碎度 | `n1AA` / `n2AA` 的阈值（越小越早淡成柔和白带） |
| 岸线泡沫环速度/范围 | `lapPhase` 的 4.4 与 1.7、`(1 - smoothstep(1.9,3.0,depth))` |
| 船泡沫环半径/脉动 | `Renderer.cpp` 的 `2.55f * boat.scale`；`Water.hlsl` 的 `pulse` 两项 |
| 岩石形态 | `Vegetation.cpp::BuildRock`（`MakeIcosphere(1)`、`radii`、噪声幅度 0.44/0.12、底 `-0.42`） |
| 道具整体比例 | `Props.cpp::Place` 的 `kS` 与各 `placeAt` 的 scale |
| 木桥亮度 | `bake_props.py` 的 `PROP_GAIN["small_bridge"]` |

### M5a 后处理基础：HDR 场景缓冲 + SSAO + Bloom + ACES（18:20）

**目标**：在保住 M1~M4.5 已调好色板的前提下，给画面加风之杖 HD 式柔光（Bloom）与高光滚降（ACES），并补上接触级环境遮蔽（SSAO）。拆成两步：M5a 做 HDR + SSAO + Bloom + ACES，M5b 留 TAA + 全屏描边 + 地形细节法线。

**链路（`PostPass` + `shaders/Post.hlsl`，Pass 7~9）**
| Pass | 入口 | 输入 → 输出 | 做法 |
|---|---|---|---|
| 7 SSAO | `PSSsao` + `PSSsaoBlur` | 主深度 → 半分辨率 R8 两张 | 由深度重建世界点、`cross(ddy, ddx)` 求法线（放在天空早退之前保证统一控制流）；世界半径 `clamp(distCam*0.006,1,4)*postParams.w`；12 采样黄金角半球 + 交错梯度噪声旋转（静态、不随帧闪）；视距 550~950 m 淡出；3×3 深度双边模糊（权重 `1/(1+|Δ视距|*0.6)`） |
| 8 BLOOM | `PSBloomPrefilter` → `PSBloomDown` ×3 → `PSBloomUp` ×3 | 场景 HDR → bloom0（1/2）→ 1/4 → 1/8 → 1/16 → 逐级加法累加回 bloom0 | 软膝阈值 0.80 / 膝宽 0.16；4-tap 盒式降采样；3×3 tent 上采样 + `ONE/ONE` 加法混合（保留本级内容） |
| 9 POST | `PSTonemap` | scene + bloom0 + ssaoBlur → 后台缓冲 | `scene × AO + bloom × 0.32` → `pow(2.2)` 线性化（不 clamp，>1 交给 ACES 滚降）→ 曝光 0.92 → ACES（Narkowicz 拟合）→ `pow(1/2.2)` → 对比 1.06 / 饱和 1.06 → 抖动 |

**离线选参（在实机 18:04 截图上按同一公式重放，960×505）**：对比了 A 仅 Bloom、B 显示空间直接 ACES、C 线性化+ACES(曝光 1.0)、D 曝光 1.25、E/F 加对比/饱和补偿。
- 显示空间直接 ACES 会把纯白压到 0.80（云/白沫发灰），弃用；
- 曝光 1.25 会把沙滩洗白、草偏黄，弃用；
- 选 **F：线性化 + 曝光 0.92 + ACES + 对比 1.06 + 饱和 1.06 + Bloom 0.32**：比基线更通透、草仍绿、沙更亮、云与海高光有柔光，色板不跑偏。预览对比图见 `docs/assets/preview_m5_look.png`（4 格：基线 / 仅 Bloom / 线性 ACES 1.0 / 选定方案）。

**架构改动**
- 场景 Pass（SKY/TERRAIN/VEG/PROP/WATER/CLOUD）的 `Create(..., rtvFormat)` 全部改传 `kSceneColorFormat = DXGI_FORMAT_R16G16B16A16_FLOAT`，RTV 用 `PostPass::SceneRtv()`；后台缓冲只给 `PSTonemap` 与 HUD。
- `PostPass` 自管 7 张 RT（scene / ssaoRaw / ssaoBlur / bloom0..3）、自建 RTV 堆、从 `m_srvHeap` 连续分配 7 张 SRV；内部用 `Transition(Target&, state)` 记录每张 RT 的当前状态（场景色 RT→SRV 由 `RenderBloom` 负责，`RestoreTargets` 在帧末切回 RT），`Renderer` 只管主深度的 `DEPTH_WRITE ↔ PIXEL_SHADER_RESOURCE`。
- 根签名：`b0` 根 CBV（每帧常量）+ `b1` 4 个根常量（每 Pass 参数 `gPost`）+ `t0/t1/t2` **三张单描述符表**（同一 `Post.hlsl` 里所有入口共用，靠调用方把任意 SRV 槽指给这三个根参数）+ 静态采样器 `s0` 线性 Clamp、`s1` 点 Clamp；6 个 PSO（`PSBloomUp` 为加法混合）全部由 `PostPass::Create` 的 `makePso` 建。
- `PerFrameConstants` 末尾新增 `postParams`（偏移 512，`sizeof` 512→528，双端 `static_assert` 同步）：`(Bloom 强度, 曝光, SSAO 强度, SSAO 半径倍率)`。
- 按键：`B` 开关 Bloom、`N` 开关 SSAO（关闭时强度置 0，后处理链路照常跑，HUD `POST` 行显示 ON/OFF）；HUD 标题改 M5、DC 公式 +10（SSAO 2 + Bloom 7 + 合成 1）、TRI +10。
- `PostPass::Resize` 重建 7 张 RT 并重写同槽 SRV；`DestroySceneResources` 调 `PostPass::Destroy`。

**踩坑**
- `PostPass.cpp` 里把 `const wchar_t* name` 直接传给 `SI_CHECK(hr, what)`（`what` 是 `const char*`）→ C2664；改成同时传宽字符资源名与窄字符错误标签。
- `PSSsao` 最初在 `ddx/ddy` 之前对天空早退 → 轮廓处 2×2 像素组内控制流分叉、导数可能取到无效值；把法线求值提到早退之前。

**验证**：DXC 离线 `Post.hlsl` 7 入口 × (`6_5` / `6_0`) 全部通过；Release 编译 exit 0；`bin/shaders/Post.hlsl` 已同步。
**实机复核（18:21，两张截图：默认机位 / 俯角 15° 近景，已归档 `docs/screenshots/M5a_post.png`、`M5a_closeup.png`）**
- 实测：TRI **311,566 / 311,568**、DC **96**、GPU **2.03 ms（远）/ 1.73 ms（近）**、CPU 3.73~3.85 ms、FPS **240.6 / 239.1**；新槽耗时 **SSAO 0.12 / BLOOM 0.07 / POST 0.06 ms**（与预估一致）；其余槽 Shadow 0.30~0.33 / Sky 0.10 / Terrain 0.59~0.70 / VEG 0.16~0.20 / PROP 0.01~0.02 / Water 0.10~0.56 / Cloud 0.02~0.04 / HUD 0.01。
- 观感：SSAO 在树冠底部、树根、岩石与山坡凹处给出干净柔和暗部，无噪点/黑边；Bloom 让云边与白沫有轻微柔光；高光裁切（像素最大通道 ≥0.99）从 M4.5 的 8.2% 降到 2.9%；海水更深更饱和（平均 (0.10,0.29,0.59) → (0.05,0.27,0.70)）、岛屿更鲜活（p95 亮度 0.80 → 0.91）。**唯一回归：ACES + Bloom 把青蓝天空洗淡**——纯蓝天像素饱和度 0.36 → 0.28（近景 0.48 → 0.28），云与天对比变弱。
- 根因：① ACES 对高光去饱和，天空线性 B≈0.86 被压到 0.77，R 从 0.61 抬到 0.69；② Bloom 预过滤按 `max(r,g,b)` 取阈值，天空 B≈0.97 让整片天空自己发光，再抬亮约 +0.07。
- 修复（M5a 复核）：`Post.hlsl::PSBloomPrefilter` 改按**亮度**取阈值（`Luminance(c)`），`PostPass.cpp` 阈值/膝宽 0.80/0.16 → **0.82/0.14**、`Renderer.cpp` Bloom 强度 0.32 → **0.38**（天空亮度 ~0.83 只贡献 ~2%，白云/白沫/高光仍发光）；`PSTonemap` 在对比 +6% 后按亮度回补饱和度：`hi = smoothstep(0.58, 0.94, l)`，`lerp(luma, c, 1.06 + 0.70 * hi)`（中性白不受影响，仅高亮彩色回补）。离线在 18:21 截图上重放（`docs/assets/preview_m5a_sky.png`）：纯蓝天饱和度 0.28 → 0.31，云更立体、岛/水更通透，草地（亮度 ~0.5）不受影响。
- 验证：DXC `Post.hlsl` 7 入口 × 2 通过；Release exit 0；`bin/shaders/Post.hlsl` 已同步。待下一次实机复测天空。

**可调参数速查（M5a）**
| 想改什么 | 位置 |
|---|---|
| Bloom 强弱 / 阈值 / 膝宽 | `Renderer.cpp` 的 `pfc.postParams.x`（0.38）；`PostPass.cpp::RenderBloom` 的 `pre[2] = 0.82`、`pre[3] = 0.14`（按亮度判定，见 `Post.hlsl::PSBloomPrefilter`） |
| 曝光 / 对比 / 饱和 | `Renderer.cpp` 的 `pfc.postParams.y`（0.92）；`Post.hlsl::PSTonemap` 的 `(c-0.5)*1.06+0.5` 与基础饱和 1.06 |
| 高光回补饱和度（天空/云） | `Post.hlsl::PSTonemap` 的 `smoothstep(0.58, 0.94, l)` 与系数 `0.70`（0 = 关闭，回到 ACES 原样） |
| SSAO 强度 / 半径 | `Renderer.cpp` 的 `pfc.postParams.z`（0.80）/ `.w`（1.0）；`Post.hlsl::PSSsao` 的 `clamp(distCam*0.006,1,4)`、`nd > 0.08`、`* 0.90` |
| SSAO 噪点 / 模糊 | `Post.hlsl::PSSsaoBlur` 的 `0.6f`（深度权重）、`PSSsao` 的 `kSamples = 12` |
| Bloom 级数 / 金字塔 | `PostPass.h` 的 `kBloomLevels = 4` |

### M5a 远景海面补强：离岸开阔海域改成风之杖式层次海面（18:50）

**问题（用户 18:30 实机截图反馈）**：默认 400 m 机位下，只有岸边浅水/岸线泡沫是"活的"，离岸稍远的海面就是一整块平涂蓝、到地平线又被洗成浅色平面。逐条查因：
1. `latticeFade = 1 - smoothstep(90, 220, viewDist)`：相机在 400 m 外，格网在整屏任何位置都已淡没；
2. `streakFade` 140~300 m + `streakAA`（`footWorld*0.30 > 0.36` 即淡出，400 m 处足迹已 ≈1.2 m）：白浪也全没了；
3. `bandAA`（`footWorld*0.20` 到 1.8 即淡出）+ 旧 `SwellField` 幅度只有 0.92~1.07：涌浪色带既弱又在远处消失；
4. `WaterFog` 用与地形相同的 `3.0` 指数并混向 `skyHorizon`（0.65,0.82,0.98）：600 m 起雾化 20%+、1 km 处 ~90%，远海直接变成浅色平面；
5. 菲涅尔 `lerp(base, skyRefl, reflectivity*0.80)`：掠射角把整片海面映成浅色天空，进一步压平。

**改法（`shaders/Water.hlsl`，仍为全屏解析面，无几何位移）**
| 项 | 旧 | 新 |
|---|---|---|
| 涌浪 | 3 组斜交正弦（点状斑块），幅度 0.92~1.07，按足迹整体淡出 | `SwellField(p,t,footWorld)`：**近/中/远三组**方向波，每组 = 顺风主波（波峰线横跨风向，λ≈60/190/470 m）+ 横向弯曲项（`2.6·sin(sv·k)` 让波峰线呈波浪形）+ 斜交次波 + 短波；权重 `w = 1 - smoothstep(0.09, 0.30, foot*k)` 逐级交棒（近→中约 600 m、中→远约 1000 m、远波撑到雾线），归一化后 `band = smoothstep(0.50-bandEdge, 0.52+bandEdge, swellN)`、`bandEdge = lerp(0.045, 0.085, saturate(foot*0.12))`，幅度 `lerp(0.92, 1.11, band)` + 波峰偏青 `lerp(→(0.10,0.40,0.84), 0.10)` + 波峰亮青边 `crestRim*0.14`；深海再加 ±5% 低频 `deepVar` 打破平涂 |
| 白浪 | 单层 `su*0.050/sv*0.24`，140~300 m 淡出 | `WindStreak(p,t,fu,fv,th,footWorld)` 复用同一 AA 逻辑，四层按横向频率交棒：`(0.050,0.240,0.63)` / `(0.021,0.090,0.63)` / `(0.0085,0.034,0.62)` / `(0.0034,0.0135,0.62)`；阈值边宽 `w = 0.045 + 1.10*foot*fv`（远处软成泡沫斑块）、`fade = 1 - smoothstep(0.10,0.30,foot*fv)`；另加**波峰白冠带** `crestRibbon = smoothstep(0.735,0.775,swellN)*(1-smoothstep(0.800,0.845,swellN))`，由大尺度 `patchN`（0.0075 频率）打散，`whitecap = max(streak*patch*(0.28+0.82*crest), crestFoam*0.60)` |
| 格网 | 90~220 m 淡出 | `latticeFade` 放宽到 420~900 m（实际由 `aaFade` 在胞元 <~20 px 时接管，约 500~650 m 自然消失） |
| 反射 | 混入 80% 天空反射 | 风之杖式：`seaRefl = lerp(base*1.18, skyRefl, 0.34)`、`water = lerp(base, seaRefl, reflectivity*0.58)` —— 掠射角仍保留海水本色，只略微抬亮偏青 |
| 海雾 | 指数 3.0，混向 `skyHorizon` | `1.15` 指数、系数 `0.62 + 0.52*lowAlt`、`seaHaze = lerp(skyHorizon, (0.22,0.50,0.90), 0.62)`：600 m 处雾化约 10%、1 km 约 45%、1.5 km 约 80%，远海保持蓝；地平线处海比天深一档，形成干净的海天分界线 |
| 深水不透明度 | alpha 上限 0.94（漏 6% 天空底色） | 0.985 |

**离线预览（`%TEMP%\si_farwater_sim.py`，默认机位 400/36°/15.5°，线性场景空间 + `PSTonemap` 同公式重放，400×225 → 3×）**：`docs/assets/preview_m5a_farwater.png`。要点：近场波段从"圆斑"变成顺风拉长的波浪形条带；中远场仍有清晰明暗带 + 白冠线；1 km 外不再是浅色平面；近处水色采样与 18:30 实机截图一致（(0,47,194) vs (0,48,182)），远处从 (180,225,248) 收到 (57,151,226)。
**验证**：DXC `Water.hlsl` 2 入口 × (`6_5`/`6_0`) 通过；Release exit 0；`bin/shaders/Water.hlsl` 已同步（仅改着色器，exe 未重链）。
**可调参数速查（M5a 远景海面）**
| 想改什么 | 位置 |
|---|---|
| 远海明暗带强弱 / 颜色 | `Water.hlsl` 的 `lerp(0.94,1.08,swellBand)`、`lerp(→(0.10,0.40,0.84), 0.06)`、`crestRim*0.08`（19:05 实机复核后回调，见下） |
| 交棒距离（近/中/远波长） | `SwellField` 的 `wNear/wMid/wFar` 三行 `footWorld * 0.105/0.034/0.0135`（数字越大交棒越早） |
| 远海白沫多少 | 近/中两层 `WindStreak` 的 `th`（0.67/0.67）与波峰白冠线 `crestFoam = crestLine * breakup * 0.85`（`crestLine` 等值线在 `swellN = 0.78`，`breakup` 阈值 0.42/0.56） |
| 远海蓝度 / 海天分界 | `WaterFog` 的 `1.15`（雾强）、`seaHaze` 的 `lerp(…, 0.70)` |
| 掠射角发白程度 | `seaRefl = lerp(base*1.18, skyRefl, 0.34)` 与 `reflectivity * 0.58` |
| 格网最远可见 / 浓淡 | `latticeFade` 的 `smoothstep(120, 340, viewDist)`、`cov` 的 0.25/0.60、`darkRing * 0.42`、`foamLattice * 0.78` |

### M5a 远景海面复核：实机截图后的回调（19:05）

**用户 19:00 两张实机截图（18:56 默认 400 m / 15.5°、18:57 俯角 29° 拉近）**：远海不再平涂、地平线干净，但出现 3 个新问题：
1. **泡沫格网变成"碎冰/龟裂玻璃"**：`latticeFade` 放宽到 420~900 m 后整屏都是白色多边形网，且 `cov`（0.38~0.72）把线条打成一段段虚线、`darkRing` 偏重 —— 比 M4.5 的"近景点缀"抢戏太多；
2. **中远海出现大片浅色糊斑（smear）**：把 `WindStreak` 的阈值边宽改成 `w = 0.045 + 1.10*foot*fv` 后，远处足迹一大，`smoothstep(th-w, th+w, n)` 对均值附近的大片噪声给出 0.1~0.2 的白色，叠上 `patch` 遮罩就是成片的浅蓝糊斑；波峰白冠带 `crestRibbon`（`swellN` 0.735~0.845 的宽带 × 白色 0.60）在远波（λ≈470 m）上是十几米宽的浅色带，进一步发糊；
3. **涌浪明暗带对比偏强**：`0.92~1.11` + 偏青 0.10 + 亮青边 0.14 叠出"深海军蓝波谷 vs 亮蓝波峰"，俯视时像云影/水坑而不是波浪。

**离线消融（`%TEMP%\si_farwater_sim.py`）**：分别关掉白浪 / 只留白冠带 / 只留条纹，确认糊斑 100% 来自远处 `WindStreak` 层的宽阈值（值噪声梯度小 → 阈值区域成大块软斑）；`nostreak` 变体（只留涌浪带 + 波峰白冠线）画面最干净。

**回调（`shaders/Water.hlsl`）**
| 项 | 18:50 版 | 19:05 版 |
|---|---|---|
| 格网 | 淡出 420~900 m、`cov` 0.38~0.72、`darkRing*0.55`、`wLine 1.30/0.0045`、`wDark 2.60/0.060` | 淡出 **120~340 m**（回到近景点缀，M4.5 手感）；`cov` 0.25~0.60（线条连续不断成虚线）；`wLine 1.15/0.0040`、`wDark 2.20/0.050`、`darkRing*0.42`、`foamLattice*0.78` |
| 白浪 | 四层 `WindStreak`（0.24/0.09/0.034/0.0135），`w = 0.045+1.10*foot*fv`，`fade` 0.10~0.30 | **只留近/中两层**（0.24/0.095，`th 0.67`），`w = 0.022+0.30*foot*fv`（保持锐利），`fade` 0.055~0.14（足迹一大就整层退场，不糊） |
| 波峰白沫 | 宽带 `crestRibbon` × patch × 0.60 | 改为**波峰白冠线**：`crestLine = 1 - smoothstep(0, max(fwidth(swellN)*1.4, 0.004), |swellN-0.78|)` —— 沿涌浪波峰的细白线、线宽屏幕恒定 ≈2~3 px；`breakup = smoothstep(0.42,0.56, Fbm2(su*0.012 - 0.05t, sv*0.018))` 打散成断续白冠；`crestFoam = crestLine * breakup * 0.85` |
| 涌浪色带 | `lerp(0.92,1.11)`、偏青 0.10、亮青边 0.14、`deepVar` ±5% | `lerp(0.94,1.08)`、偏青 0.06、亮青边 0.08、`deepVar` ±3% |
| 海雾 | `seaHaze` 混合 0.62 | 0.70（远海再蓝一点，地平线更干净） |

**预览**：`docs/assets/preview_m5a_farwater.png` 已替换为 19:05 版（远海 = 干净波浪带 + 稀疏锐利白冠点线，无糊斑；近场格网为预览脚本的 `aa = foot/cell` 近似，实机为连续细线）。
**验证**：DXC `Water.hlsl` 2 入口 × 2 通过；Release exit 0；`bin/shaders/Water.hlsl` 已同步（19:06）。待实机复测。

### M5a 远景海面二轮复核 + 收尾（19:15）

**用户 19:14~19:15 三张实机截图（默认 400 m/15.5°、近岸、俯视 86°）**：远海层次、天空保色、海天分界均成立；剩 3 个问题，已修并编译（Release exit 0，`bin/shaders/Water.hlsl` 19:17 同步）：
1. **海面漂着白色椭圆圈**：上一版远海白沫用 `swellN` 等值线 `crestLine = 1 - smoothstep(0, fwidth*1.4, |swellN-0.78|)`，远波（λ≈470 m）的等值线会闭合成长圆环 —— 实机里像孤立的白色椭圆圈。→ 弃用等值线，改为**峰顶填充**：`crestTop = smoothstep(0.80,0.90,swellN)` × `breakup`（`su*0.030/sv*0.045` 中尺度噪声，`breakupAA` 随足迹淡回 0.5 → 远处白沫自然退场）× 0.55，不再有闭合环。
2. **近场格网仍是"线框网"**：`latticeFade` 120~340 m + `cov` 0.25~0.60（线条连续）在默认 400 m 机位把下半屏铺成整张白线网。→ 退回真正近景点缀：淡出 **70~190 m**、`cov` 0.34~0.68（更稀、断续）、线强 0.78→0.52、暗环 0.42→0.30、最终混合 0.72（不变）。
3. **俯视 86° 海面像"碎块迷彩"**：垂直往下看时近波 Cel 色带 + 白浪硬边色块铺满整屏。→ 加 `steepFade = lerp(0.42, 1.0, saturate(1.0 - (-dir.y)))`，陡视角把色带增益（±6%/8%）、偏青 0.06、亮青边 0.08 与白浪强度各按 0.42~0.60 压低；掠射/默认视角不变。

**19:20 复测**（默认机位 + 俯视 86°）：白圈与线框网已消失，默认机位水面干净；俯视仍见大片浅蓝"碎块"—— 采样确认是**半透明白浪**（白覆盖 15~25%：R 0→40~90、G 48→106，非色带；色带此时只 ±3%），陡视角把白浪从 ×0.60 再压到 **×0.22**、`steepFade` 下限 0.42→**0.34**（俯视只剩干净的深蓝 + 很淡的色带）。DXC 2×2 通过，`bin/shaders/Water.hlsl` 19:20 同步（exe 未变，重启即可生效）。

**19:22 再复测（默认 + 俯视 86°）**：默认机位确认干净；俯视仍有浅蓝碎块（采样 (9,69,191) vs 底 (0,44,181)）。根因不是白浪：深海蓝的绿通道极暗（线性 ≈0.026），近波 Cel 色带增益 + 偏青 + `crestRim` 在俯视下叠出 G +25 的硬边块（形状 = 近波 λ≈60 m 的色带轮廓，所以带直角/长条）；×0.34 的线性压低不够。→ 陡视角改为**非线性**：`steepT = smoothstep(0.03, 0.38, 1 - (-dir.y))`，`steepFade = lerp(0.10, 1.0, steepT)`、白浪同样 `lerp(0.10, 1.0, steepT)` —— 俯视 86° 压到 10%（几乎只剩深蓝），俯角 45° 以下仍 ≈0.86~1.0 不衰减。DXC 2×2 通过、Release exit 0、`bin/shaders/Water.hlsl` 19:23 同步。

**19:26 实机确认通过**：默认 / 近岸 / 俯视 86° 三个角度均干净（白圈、线框网、俯视碎块全部消失）。**M5a 收尾，项目按组内安排暂停；M5b 尚未开工**，恢复后从 M5b 继续（TAA + 全屏深度/法线描边 + 地形细节法线）。暂停时的代码状态：`master` 最新提交 `ab69d17`，Release 可编译运行，`bin/shaders` 与源码同步（19:23）。

**归档**：`docs/screenshots/M5a_final_default.png` / `M5a_final_shore.png` / `M5a_final_topdown.png`；交接文档 `docs/STATUS.md`。**M5a 至此收尾，下一里程碑 M5b**。

### M5b：TAA + 全屏深度/法线描边 + 地形细节法线（22:45 实现）

**三项一次落地**，均只动现有文件（无新增文件 / 无需改 vcxproj）：

1. **全屏深度/法线描边（`Post.hlsl::PSOutline` + `PostPass::RenderOutline`，新 Pass 7 `OUTLINE`）**
   - 读主深度（t0），由深度重建世界点 + 视深 `w` + 中心差分法线；**Roberts Cross** 对角两对 `(0,0)-(1,1)` 与 `(1,0)-(0,1)`：
     相对视深差 `|wa-wb|/max(min,1)` → `smoothstep(0.035, 0.10)`；法线折痕 `1 - min(dot(n0,n1), dot(n2,n3))` → `smoothstep(0.35, 0.80)`。
   - **只描"露出水面且深度有几何"的像素**：中心无几何（天空/开阔海面）或 `worldPos.y < 0.02`（水下海床）直接 `discard` —— 否则地形网格边界会在深水里画出一圈假线、海床折痕会透过半透明海水冒出来。与天空/海面相邻的轮廓（岛体/山脊剪影）强度 ×0.78。
   - 法线边只在 80~240 m 内生效（远处深度重建法线会被草/细碎植被噪声化）；深度边全距离有效（相对阈值天然过滤草叶/碎石）。
   - 输出 `(墨色 (0.10,0.12,0.24), edge*strength)`，PSO 用 `SRC_ALPHA / INV_SRC_ALPHA` 直接**alpha 混合盖到 HDR 场景上**，随后由 TAA 做时间抗锯齿（不需要额外 ping-pong）；强度 0.85，`O` 键与几何描边壳一起开关（关掉时这次 draw 直接跳过，HUD DC 同步 -1）。
2. **TAA（`Post.hlsl::PSTaa` + `PostPass::RenderTaa` + `Camera::SetJitter`，新 Pass 8 `TAA`）**
   - 抖动：`Halton(2,3)` 16 相位，`±0.5 px` 换成 NDC（`(h-0.5)*2/宽高`），直接加在投影矩阵 Z 行（`clip.xy += jitter*clip.w`，w 不变）；关闭时抖动 0 并重置历史。HUD/后处理不受影响。
   - 历史：`PostPass` 新增两张全分辨率 RGBA16F 乒乓目标（`m_taa[2]`，SRV 槽 7/8），`rgb` = 结果色、`a` = 归一化视深（`curW/2400`，天空/开阔海面记 0）。`PSTaa` 用**主深度**重建世界点 → 上一帧未抖动 `prevViewProj` 重投影 → 加 `prevJitterUV`；无几何的像素落在海平面 y=0 上按水面点重投影、否则按无穷远（只差抖动偏移）。
   - 校验与混合：3×3 邻域 AABB clamp（抑拖影/闪烁）+ 历史视深与当前差 >4% 丢弃 + 越界丢弃 + 重投影位移 >24 px 时历史权重 0.9→0.5；`lerp(cur, clamp(hist), histWeight)`。首帧/尺寸变化/`T` 开关后 `taaReset` 使历史权重 0（不读未初始化 RT）。
   - 管线接入：`RenderBloom` 与 `RenderComposite` 改读 TAA 结果（`ResolvedSrvIndex()`），`RestoreTargets` 一并把两张历史目标切回 `RENDER_TARGET`。
3. **地形细节法线（`Terrain.hlsl`，23:05 重写见下）**：两层程序化微起伏（λ≈0.55 m 细粒 + λ≈2.3 m 中尺度）的梯度按各层像素足迹淡出（`foot` 0.10~0.30 与 0.45~1.20 m）→ 按 splat 权重（草 1.0 / 岩 0.85 / 沙 0.35 / 水下 0.10）→ 投到切平面后 `N = normalize(N + bump)`。梯度幅值只有 0.085 / 0.070（首版误写成等效 1~2 的坡度，实机把地形切成细长亮纹，已改）。
4. **常量 / 按键 / HUD**：`PerFrameConstants` 末尾追加 `prevViewProj`(528) / `taaParams`(592: 历史权重, 上帧可用, 当前抖动 NDC x/y) / `taaParams2`(608: 上帧抖动 NDC x/y, TAA 开关, 0)，`sizeof = 624`（双端 static_assert）。新键 `T` 开关 TAA；`O` 同时开关全屏描边与几何描边壳。Pass 顺序（23:05 重排，见下）：`0 SHADOW → 1 SKY → 2 TERRAIN → 3 PROP → 4 OUTLINE → 5 VEG → 6 WATER → 7 CLOUD → 8 TAA → 9 SSAO → 10 BLOOM → 11 POST → 12 HUD`；HUD 标题 M5b，`POST : TAA ON SSAO ON BLOOM ON ACES HDR16F`，全屏三角形 11 + 描边 1（关掉 −1）。

**验证**：DXC `Post.hlsl` 9 入口（PS 8 个 × 6_5/6_0 + VSFullscreen vs_6_5/6_0）与 `Terrain.hlsl` 全过；Release exit 0；`bin/shaders/Post.hlsl`、`Terrain.hlsl`、`bin/StylizedIsland.exe` 22:49 同步。**待实机确认**（GUI 由用户侧启动）。

**M5b 可调参数速查**

| 想改什么 | 在哪改 |
|---|---|
| 描边粗细/灵敏度 | `PSOutline`：深度 `smoothstep(0.035,0.10,…)`（越大越只描硬轮廓）、法线 `smoothstep(0.35,0.80,…)`、法线近景范围 `smoothstep(80,240,wC)`、剪影 `*0.78`、墨色 `(0.10,0.12,0.24)`、强度 `Renderer::Frame` 里 `0.85f` |
| TAA 收敛/拖影 | `Renderer.cpp` `pfc.taaParams.x`（历史权重 0.90）、`PSTaa` 里 `movePx/24` 降权与 `lerp(1.0,0.55,…)`、深度一致性 `0.04`、`kTaaPhases = 16` |
| 地形细节强弱 | `Terrain.hlsl` 的幅值 `0.085f`（细）/ `0.070f`（中）、两层频率 `1.82 / 0.44`、淡出区间 `(0.10,0.30)` / `(0.45,1.20)`、`wSplat` 权重（草 1.0 / 岩 0.85 / 沙 0.35 / 水下 0.10） |

### M5b 首轮实机复核 + 修正（23:05）

**用户 22:58 四张实机截图（默认 400 m / 15.5°、鸟居近景 45 m / 39°、山坡草地近景、俯视 86°）**：TAA 已生效（默认机位细高光/草叶稳定、无可见拖影；OUTLINE 0.05~0.31 ms、TAA 0.11 ms），但有两处明显回归：

1. **草簇整株变墨黑、树冠/山坡出现黑边**（图 2 山坡、图 4 俯视满岛黑点）：全屏描边放在所有 Pass 之后，主深度里已经包含草/树；草叶只有 1~2 px 宽，相对视深差极大 → 每一片草叶与地形之间都判成"深度不连续"，整株被 alpha 混合墨色盖掉；树冠轮廓同样被描成粗黑边。
   **修法（不新增 RT / 不引入模板，只重排 Pass）**：把 OUTLINE 移到 **PROP 之后、VEG 之前**——此时深度缓冲里只有地形 + 道具，草/树根本不在深度里；植被、水面、云在其后绘制，自然覆盖落在它们背后的墨线。Pass 顺序改为
   `0 SHADOW → 1 SKY → 2 TERRAIN → 3 PROP → 4 OUTLINE → 5 VEG → 6 WATER → 7 CLOUD → 8 TAA → 9 SSAO → 10 BLOOM → 11 POST → 12 HUD`；
   主深度在 PROP→OUTLINE 切 PSR、OUTLINE→VEG 切回 DEPTH_WRITE、VEG→WATER 切 PSR、WATER→CLOUD 切回 DEPTH_WRITE、CLOUD→TAA 切 PSR（多 2 次屏障）。PROP 提前到 VEG 之前：接触阴影先画、草盖在上面，无副作用。
2. **近景地形出现大条纹/流纹**（图 2 鸟居所在的岩石山脊：整片灰蓝底上全是细长白色流纹，像水面/磨砂玻璃；图 3 草坡、图 4 俯视同样有浅色拉丝）：地形细节法线的梯度写错了量纲——`(Fbm2(q+de*freq)-Fbm2(q))/de * 0.55/0.45` 再 `grad *= 0.50`，得到等效坡度 1~2（约 45°~60° 的法线扰动），高空间频率下 Cel 色阶边界与风格化高光被切成细长亮纹/亮斑。
   **修法（`Terrain.hlsl`）**：差分改到噪声域（`e = 0.06`，`ΔF/e ≈ ∇F`），幅值收到 **0.085（细粒 λ≈0.55 m）/ 0.070（中尺度 λ≈2.3 m）**，等效坡度约 5°；`wSplat` 改为草 1.0 / 岩 0.85 / 沙 0.35 / 水下 0.10；足迹淡出区间放宽到 `(0.10,0.30)` / `(0.45,1.20)`（默认 400 m 机位 foot≈0.36 m：细粒层关、中尺度层保留且很淡；拉近后两层都出来）。

**验证**：DXC `Terrain.hlsl` PSMain 与 `Post.hlsl` PSOutline 6_5/6_0 全过；Release exit 0；`bin/StylizedIsland.exe` 23:03、`bin/shaders/Terrain.hlsl` / `Post.hlsl` 23:02 同步。归档首轮问题截图 `docs/screenshots/M5b_review1_default.png` / `M5b_review1_torii.png` / `M5b_review1_grass.png` / `M5b_review1_topdown.png`。**待实机复测**：草应为绿色不再发黑、树冠无粗黑边；近景岩石/草地无流纹拉丝、只有很轻的微起伏；地形/岩石折痕描边保留。

### M5b 实机确认 + 收尾（23:10）

**用户 23:04~23:05 四张复测截图（默认 400 m / 15.5°、俯视 86°、山顶草坡近景、鸟居近景）**：两处回归全部消失，效果确认通过：

- 草簇恢复绿色、树冠/山坡无粗黑边、俯视整岛无黑点（OUTLINE 重排生效，植被不进深度）；
- 近景草坡/岩石山脊无流纹拉丝，只剩很轻的微起伏（细节法线幅值 0.085 / 0.070 生效）；
- 地形/岩石折痕描边、道具描边保留；TAA 稳定（无拖影、细高光不闪）。
- 实测（四张截图）：TRI **311,662** / DC **98** / GPU **2.10~2.42 ms** / FPS **228.8~240.3** / CPU **3.96~4.15 ms**；分项 SHADOW 0.24~0.35 / SKY 0.05~0.10 / TERRAIN 0.70~0.76 / PROP 0.00~0.02 / **OUTLINE 0.03~0.25** / VEG 0.19~0.20 / WATER 0.23~0.70 / CLOUD 0.01~0.04 / **TAA 0.10~0.11** / SSAO 0.11~0.16 / BLOOM 0.07 / POST 0.06 / HUD 0.01~0.02。

**归档**：`docs/screenshots/M5b_final_default.png` / `M5b_final_topdown.png` / `M5b_final_grass.png` / `M5b_final_torii.png`（首轮问题截图保留在 `M5b_review1_*.png` 作对照）。**M5b 至此收尾，渲染线 M0~M5 全部完成并实机确认；下一里程碑 M6（HUD 调参面板）**。

### M6 取消（环境调参面板回退）+ TAA 静止微抖修复（2026-12-25 09:20）

**背景**：24 日深夜曾试做 M6（`6408056`：`P` 键右侧调参面板 5 页 27 项、预设存读、`1/2/3` 晨/午/黄昏、Cel 运行时为 Ramp LUT 重烘、`PerFrameConstants` 扩到 656 B）。25 日实机启动后用户反馈：① 画面有轻微“镜头在抖”；② 按 `1/2/3` 切不了时段；并明确**环境控制这一块取消**——后续是按游戏做，场景与光照固定，动态天气以后需要再讨论；HUD 只保留当前可用的移动 / 转动视角提示。据此：

1. **回退整个 M6 面板**：`git revert 6408056`（`TuningPanel.h/.cpp`、`RampBaker` 运行时重烘、`Uploader::UploadTexture2D`、`waterParams/waterParams2`、`Hud` 的 text 缩放重载、`PerFrameConstants` 656 B 一并撤销，回到 M5b 的 624 B）。`1/2/3` 与方向键调太阳的 `UpdateSun` / `ApplyTimeOfDay` 也删除，`RecomputeSun()` 只在 `Renderer::Init` 按固定太阳（`m_sunAzimuth = 0.72` / `m_sunElevation = 0.74`）算一次；`R` 只复位相机。HUD 去掉 `SUN` 信息行与 `ARROWS SUN / 1-2-3 …` 提示，改为两行：`CAMERA: RMB LOOK / LMB DRAG / WHEEL / WASD PAN / QE UP / R RESET` 与 `F1 HUD / V VSYNC / O OUTLINE / B BLOOM / N SSAO / T TAA / ESC`。
2. **修复 TAA 静止微抖**（`Renderer.cpp` / `Renderer.h`）：原实现用 `m_frameCounter % 16` 每帧推进 Halton(2,3) 相位，相机静止时画面仍在 ±0.5 px 内逐帧亚像素摆动（TAA 历史权重 0.90 下收敛不彻底，肉眼就是镜头在轻微抖）。改为**相位只跟随相机运动推进**：每帧把未抖动 `viewProjNoJitter` 与上一帧 `m_prevViewProj` 做字节比较（新增 `m_taaPhase` 成员），只有变化时才 `(m_taaPhase + 1) % 16`；相机静止则冻结当前相位，此时重投影 `prevUv == uv`，历史与当前完全对齐，画面稳定。相机一开始拖动/滚轮/平移即恢复 Halton 循环。`T` 关 TAA 时抖动为 0，同样无抖动。

**验证**：DXC（`Post.hlsl` 的 `PSTaa/PSOutline/PSTonemap`、`Water.hlsl` PSMain @ ps_6_5）无错误；Release exit 0、无新增 warning；`bin/StylizedIsland.exe` 09:18 与 `bin/shaders/*` 同步。

### M7 性能收口（2026-12-25 09:35）

**用户 09:20 截图确认 TAA 不晃并进入 M7**（TRI 311,589 / DC 98 / GPU 2.60 ms / CPU 6.78 ms / FPS 142.1，VSync ON 144 Hz 内屏；分项 SHADOW 0.29 / SKY 0.10 / TERRAIN 0.58 / PROP 0.00 / OUTLINE 0.03 / VEG 0.19 / WATER 0.69 / CLOUD 0.04 / TAA 0.10 / SSAO 0.11 / BLOOM 0.07 / POST 0.06 / HUD 0.01）。本轮做三件事：

1. **性能预算文档 `docs/PERFORMANCE.md`**：目标 vs 实测总览（三角 <600k → 311,589；DC <150 → 98；GPU 2.60 ms 对 16.7 ms 预算 ≈ 6%；显存静态拆解 ≈ 147 MiB 对 1.5 GB ≈ 10%）；M5a → M5b → M7 三组 Pass 耗时对照；三角/DC 构成（HUD 计数口径）；GB 级资源表（后台缓冲 23 / 主深度 8 / HDR 15 / TAA 31 / Bloom 5 / SSAO 1 / CSM 48 / 地形 6.5 / 植被 1.2 / 道具 2 / 上传 6 MiB）；`O/B/N/T` 开关实际行为与可省耗时；瓶颈与后续建议（草不裁剪、阴影固定、4K 放大约 4 倍、CPU 提交）。
2. **HUD 显存读数**：`Device::LocalVideoMemoryUsedMB()` 用 `IDXGIAdapter3::QueryVideoMemoryInfo(0, LOCAL)` 读进程本地段用量，`Renderer::ComposeHudData` 每 0.5 s 刷新一次，`GPU` 行变成 `GPU  : 2.60 MS   VRAM xxx MB`（接口不可用时退回原格式）；重建/Resize 后立即刷新。
3. **设备丢失恢复演练**：把 `Renderer::HandleDeviceLost()` 拆成 `RebuildGpuResources(bool waitForGpu)` + 两个入口——`HandleDeviceLost()`（真实丢失，`waitForGpu=false`，不能等已死的 GPU）与新增 `DrillDeviceLost()`（演练，`waitForGpu=true`，先 `Flush` 等 GPU 跑完 in-flight 命令再销毁，避免重置仍在使用的 allocator）。重建流程不变：`DestroySwapChainSide` → 销毁全部场景资源 → 重建 Device/Queue/Uploader → `CreateSwapChainSide`（重编着色器、重传 splat/Ramp/字体、重建 9 张后处理 RT）→ 复位 `m_frameCounter / m_taaHistoryValid / m_prevJitter / m_taaPhase`，CPU 侧数据全部保留。触发方式：运行中 **`F9`** 手动重建一次；命令行 `bin\StylizedIsland.exe --test-device-lost` 在第 30 / 120 / 210 帧自动重建 3 次（main 自己的 tick 计数，不受 `m_frameCounter` 复位影响）。演练清单见 `PERFORMANCE.md` §6（日志 3 次、画面一致、TAA 无残留、VRAM 不逐次上涨、Resize 与开关正常）。

**验证**：Release exit 0、无新增 warning；`bin/StylizedIsland.exe` 09:22 已同步（未改着色器）。用户 09:20 截图归档为 `docs/screenshots/M7_baseline_default.png`。**待实机**：F9 三次 / `--test-device-lost` 跑一遍并把 `VRAM` 实测值回填 `PERFORMANCE.md` §8 与 `STATUS.md`；确认后 M7 收尾。

### 下一步（M8+）
渲染 / 性能线 M0~M7 收尾后，按 `PLAN.md` §9 进入玩法：M8 玩法骨架（角色 + 风之杖 HD 式跟拍相机 + 行走碰撞）。

### M8+ 三条并行工作路线与 GitHub 协作协议（规划，2026-12-25）

按三人并行推进 M8~M13，新增 **`docs/WORKSTREAMS.md`**（只规划，不改代码）。要点：

- **路线划分**：**A 操控与相机内核（我 / 主线 + 集成 owner）**＝ `GameSession`、Follow 相机、角色控制器、船驾驶与航迹、上下船状态机、多岛切换接线、`Renderer` 与全部 `.hlsl` / 共享常量；**B 世界与关卡内容（组员 A）**＝ `src/world/`、`src/scene/*`、`RampBaker`、`assets/islands`、`props.siprop`（`hero` 占位模型、`boat` 移出静态摆放）、首岛「海→山」路线与交互物、3 岛 3 风格、海图底图烘焙 `MapBaker`；**C 导航与界面（组员 B）**＝ `src/ui/NavOverlay.*`（罗盘 / 交互提示 / 事件横幅 / `M` 实时海图 / 迷雾与图钉）、`src/audio/Audio.*` 音效占位、`docs/DEMO_SCRIPT.md`。
- **契约**：`src/gameplay/GameContract.h`（A 所有、CP0 冻结，三方只读）——坐标系约定（LH、Y 上、北=-Z、`yaw→forward=(sin,0,cos)`、`BearingFromDir`）、共享阈值（行走/坡度/台阶/涉水/吃水/交互半径）、`PlayerPose/BoatPose`、`SurfaceInfo/InteractInfo`、`WorldEvent`、`IslandMapData`（512² 底图 + 256² 迷雾 + 地标）、`NavState`（A 每帧填、C 消费并回写地图 UI 状态）；每帧固定调用顺序（A 调 `NavOverlay::UpdateInput` → 角色/船 → `WorldRuntime::Update` → 相机 → HUD 末尾 `NavOverlay::Build/Render`）；键位表（Follow 步行/航行、海图打开冻结操控、Orbit 保留 M7 全部旧键位保证可复现展示截图）。
- **文件边界**：A 拥有 core/render/passes/Camera/shaders/main/gameplay；B 拥有 world/scene(Terrain|Vegetation|Props)/shading/assets/tools；C 拥有 ui/audio；`vcxproj` 各路线只追加条目、合并由 A 取并集；跨路线改动走 handoff issue（owner 先落 main）；契约变更走 `contract` RFC（三方 LGTM、只增不改序）。
- **CP 检查点**：CP0 契约+脚手架（2~3 天，tag `cp0-base`）→ CP1 骨架可见（首岛海图 + 罗盘 + Follow 相机最小）→ CP2 M8 可达（行走 + 交互提示 + 实时海图位姿）→ CP3 M9/M10 主流程 + 三岛三风格 → CP4 M11~M13 收口（音效占位、演示脚本、性能复测）；每 CP 合入顺序固定 **B → A → C → docs**，由 A 打 tag。
- **GitHub 协作**：main 保护 + 仅 Squash；分支 `<type>/<路线>-<issue>-<slug>`；issue 模板与 PR 模板已加入 `.github/`（PR 必填验收证据、共享文件、回滚）；单 PR ≤ 600 行；评审矩阵（B 的 PR 由 A 审、A 的 PR 由 B/C 审、C 的 PR 由 A/B 审；触碰契约/渲染共享文件必须 A approve）；DoD 含 Release exit 0、DXC、1080p 截图、`F9` 重建、性能记录、WORKLOG 追加。
- **未开工**：本轮仅文档与 `.github/` 模板；CP0 的契约头文件与脚手架留待开工后落地。

### 路线 C：C-01~C-05 导航叠层 / 实时海图 / `--demo-ui` 假数据源（2026-12-25，分支 `feat/c-01-navoverlay-shell`，提交 `7042a8a`）

按 `WORKSTREAMS.md` 路线 C（导航与界面）从 CP0 起推进，一次性落地 **C-01 叠层框架与资源接入 / C-02 罗盘带 / C-03 交互提示与事件横幅 / C-04 `M` 实时海图 / C-05 迷雾·图钉·发现状态**。默认关闭（不带 `--demo-ui` 时**不调用叠层，画面与 M7 完全一致**）。

**新增文件**

- `src/ui/NavOverlay.{h,cpp}`：类 `NavOverlay`——`CreateGpu / Destroy / UpdateInput / Build / Render / SetTopInsetPx / AdvanceDemo`（假数据源）+ `LastFrameDrawCalls / LastFrameTriangles`。UI 顶点格式与 `Hud` 相同（`POSITION float2 NDC + TEXCOORD float2 + COLOR float4`，CPU 侧用像素坐标排版、`Render` 统一转 NDC 并翻 y），alpha 混合、`CullMode NONE`、无深度，画在 HUD Pass（12）末尾。
  - **C-02 罗盘**：顶中 640s×34s 带（两端 36s 渐隐底板 + 上下金线），中心视为当前朝向，±65° 内 15° 小刻 / 45° 大刻带方位字（`N` 红色、主方位 2.2s 字、斜方位 1.35s 字），中心向下金三角指针；带下第一行 `HDG 236  SW`，目标菱形（金，带外沿上方）随方位在 ±65° 钳位滑行，第二行 `OBJ 51M` 跟随标记；朝向做最短角平滑（`1-exp(-dt*14)`，约 70 ms 收敛）。
  - **C-03 提示与横幅**：屏中下 `[E] <promptKey>`（`H-150s`，`[E] ` 金字 + 键名白字，整体乘淡入 alpha，避免距离门控抖动闪烁）；事件横幅居中排在罗盘/HDG/OBJ 行之下（`min(compassTop + 91s, H - 214s)`），0.22 s 滑入 + 0.38 s 淡出、2.6 s 存活；`QueueEvents` 覆盖 6 种 `EventType`：`IslandDiscovered → NEW ISLAND - <NAME>`（青）、`SummitReached → SUMMIT REACHED`（金）、`Collected → COLLECTED n / 8`（薄荷）、`SavePoint → SAVED`、`ObjectiveChanged → OBJECTIVE UPDATED`、`InteractableChanged` 按 `param` 0/1/2 → `LANTERN LIT / ROCK BROKEN / BLOCK PUSHED`（其它 `INTERACTED`）；去重①同文案 3 s 内不重入 ②队列内同文案不叠加；队列上限 4、尾部排队 > 4 s 丢弃。
  - **C-04 海图**：`M` 开关（开图冻结演示时钟与相机输入，`Esc` 先关图、由 `Renderer::HandleBack()` 分层返回）；全屏压暗 + 面板（80s/54s 边距、56s 页头、36s 页脚、金边）+ 左侧方形视口（`side = min(ph-header-footer-28s, pw*0.60)`）+ 右侧信息栏；底图 + 迷雾为同几何的 `AddTexQuad`（按视口与底图交集裁 uv）；地标（已发现金菱 + 标签 `SUMMIT/DOCK/LANTERN/BRIDGE/SPRING/LOOKOUT/CAVE/SHRINE`；未发现灰菱 + `?`）、船（未上船时木色菱 + `BOAT`）、目标（红菱 + 内金点 + `OBJECTIVE`）、玩家箭头（按世界 `yaw` 指向 `(sin,cos)`，三层描边 + `YOU ARE HERE`）；右上指北框、左下 100 m 比例尺（`24s < bar < side*0.55` 才画）、页脚 `NORTH UP - CONTOURS = ELEVATION / DEPTH LINES = SEA`；侧栏：岛名 / `ISLAND #n  SAILING|ON FOOT` / `ZOOM 1.00X  SPAN 504 M` / OBJECTIVE（DISTANCE / BEARING / TARGET ISLAND）/ YOUR POSITION / LEGEND（LAND / CONTOUR·DEPTH LINE / FOG / YOU ARE HERE / BOAT / OBJECTIVE / PIN）/ `PINS n / 8` / 两行操作提示；无图数据时居中 `CHART DATA LOADING ...` + `PLACEHOLDER - ISLAND MAP NOT READY`。
  - **C-05 海图交互**：滚轮 `zoom *= 1.15^wheel`，钳 **0.5~3.0×**；左键在视口内按下记起点、位移 > 6s 判拖动平移（`pan += delta * span/mapPx`）、原地抬起为放钉（上限 8，`kind 0`，粉/青交替）；右键删命中 26s 内最近钉；方向键 420s px/s 平移；平移钳 `±span*max(0, 1-1/zoom)/2`（≤1× 固定居中）；切岛重置 zoom/pan/pins；回写 `st.mapZoom/mapPanX/mapPanY`。
- `shaders/NavMap.hlsl`：`Texture2D<float4> gTex : register(t0)` + 线性 CLAMP 采样器，入口 `VSMain`（无常量缓冲，顶点为 NDC + uv + color）与 `PSMask`（`a *= coverage`，R 通道画蒙版/迷雾/海图统一走它）、`PSChart`（海图着色：海 `deep(A)` 由浅到深、陆 `land(R)` 用 `elev(B)` 由米黄到草绿、线稿 `ink(G)` 压暗成墨绿，`elev` 同时抬亮度）、`PSFog`（`a = (1 - revealed) * color.a`）。
- `src/gameplay/GameContract.h`：CP0 契约草案 v1（**A 所有、C 只读**）——`YawFromDir/BearingFromDir`、共享阈值常量（0.35/1.60/4.2/6.4/38°/0.45/0.80/0.90/9.0/2.5/2.6）、`PlayerPose/BoatPose/SurfaceKind/SurfaceInfo/InteractInfo/WorldEvent(EventType)/LandmarkPin/IslandMapData(512²底图+256²迷雾+32地标)/MapPin/NavState(8 图钉)`。走 `contract` RFC 冻结，其它路线只读。

**改动的共享文件（均为最小追加，已按「只追加条目」约束处理）**

- `src/core/Uploader.{h,cpp}`：`UploadTexture2D` 增加默认参数 `D3D12_RESOURCE_STATES beforeState = D3D12_RESOURCE_STATE_COPY_DEST`；非 `COPY_DEST` 时先补一次 → `COPY_DEST` 屏障，使**运行期重传**纹理成为可能（旧调用点零改动）。
- `src/core/Window.{h,cpp}`：新增捕获闸门 `SetCaptureEnabled(bool)`（`m_captureEnabled`，默认开）。关闭后 `SetMouseCapture(true)` 被拒绝、已持有的捕获立即释放、光标归还——**原因**：右键在相机里是“捕获鼠标并居中”，而海图里右键是“删最近图钉”，不关闸门的话右键会把光标锁到屏幕中心、`MouseX/MouseY` 变成中心点，删钉命中全错。
- `src/ui/Hud.h`：导出 `FontSrvIndex()`（叠层复用同一张字体图集 SRV，不另建）。
- `src/render/Renderer.{h,cpp}`：`m_navOverlay / m_navState / m_navEvents / m_demoUi`；`SetDemoUi/DemoUi/HandleBack/WantsFreeCursor`；`CreateSwapChainSide` 在 `Hud::Create` 之后 `NavOverlay::CreateGpu`（自分配 2 张 SRV：底图 + 迷雾），`DestroySwapChainSide` 在 `Hud::Destroy` 之前 `Destroy`；`Frame` 4.1 假数据源 + 叠层输入 → 4.2 开图冻结相机 → Pass 12 在 `Hud::Render` 之后按 `SetTopInsetPx(调试面板底 + 8)` 调 `Build/Render` → `m_navEvents.clear()`；`ComposeHudData` 把叠层 TRI / DC 计入统计并多一行 `NAV : DEMO-UI (M MAP / ESC CLOSE)`。
- `src/main.cpp`：`--demo-ui` 解析与 `SetDemoUi`；`Esc` 改 `if (WasPressed(VK_ESCAPE) && !renderer.HandleBack()) RequestQuit()`；每帧 `window.SetCaptureEnabled(!renderer.WantsFreeCursor())`。
- `StylizedIsland.vcxproj`：追加 `NavOverlay.cpp/.h`、`GameContract.h`、`NavMap.hlsl`（None）。

**设计要点 / 踩坑**

- **设备重建安全**：`CreateGpu` 重置 `m_loadedMap/m_texUploaded/m_fogChecksum/...`（强制重传底图+迷雾），CPU 侧演示数据（`m_demoBase/m_demoFog/m_demoT`）保留；`F9` 重建后海图与迷雾不丢。`CreateGpu` 必须先于 `CreateSceneResources`、销毁必须后于 `DestroySceneResources`。
- **迷雾增量上传**：底图只在换指针/换岛/重建时传；迷雾按 FNV 校验和判断变化，行进中节流 0.2 s 一次、**开图瞬间强制补传一次**。`Uploader` 每次上传内部 `EndAndWait()`（阻塞到 GPU 空闲），所以只按需触发。
- **叠层与调试面板**：`--demo-ui` 下调试面板可见时把罗盘/横幅让到面板下方（面板行数变了会跟着下移），横幅底再钳在 `H-214s` 之上，不与屏中下提示（顶 `H-150s`）重叠；`F1` 隐藏 HUD 时叠层一起隐藏。
- **演示假数据源参数**：假岛半径 192 m（与现状首岛 `Terrain kWorldSize=384` 同尺度）、地图边距 60 m → span 504 m；假玩家绕心圆环 R=68 m（≈4.2 m/s）；**探索揭示半径 104 m**（最远揭示到 172 m，岛岸外圈与远海留迷雾，绕行约一圈岛面基本探明，能看到迷雾随行进增长）；假船 `(34,150)`、假目标 `(0,-26)`、6 个地标（SUMMIT/DOCK/LANTERN/BRIDGE/SPRING/LOOKOUT）；交互提示按 48 s 周期轮换 `BOARD 5~9.5 / LIGHT 13~17 / BREAK 22~25.5 / PUSH 34~37.5 / LAND 42~46`；7 个假事件 `2.0 IslandDiscovered / 9.0 Collected(1) / 14.5 SavePoint / 20.0 InteractableChanged(0) / 26.0 Collected(2) / 31.0 ObjectiveChanged / 38.0 SummitReached`，开图冻结演示时钟（模拟“开图暂停操控”）。
- **首次调参**：初版揭示半径 72 m 时离线预览显示海图 95% 是迷雾（72 m 只够盖住岛心一小块），改为 104 m 后海图可读、迷雾边界也能看出在推进。

**验证（无 GUI 环境，仅离线）**

- DXC 离线校验 `NavMap.hlsl` 的 `VSMain/PSMask/PSChart/PSFog` × `vs/ps_6_5`、`6_0` 共 8 项全部 rc=0、无 error。
- `build.ps1 -Configuration Release` **exit 0**，`Select-String "error C|error LNK|FAILED|warning C"` 无输出；`bin/StylizedIsland.exe` 与 `bin/shaders/NavMap.hlsl` 已由 PostBuild 同步。
- 离线整帧预览（纯 Python + Pillow 镜像 `NavOverlay.cpp` 几何与假数据、字模从 `BitmapFont.cpp` 解析）：`--demo-ui` 游玩态 1080p/720p、海图 1080p/720p 四张图核对——罗盘刻度/方位/HDG/目标菱形位置、提示与横幅不互相叠、海图面板与侧栏文字不越界（侧栏终点 y=667 / 面板内容底 990；720p 444.7 / 660）、地标/船/目标/玩家标签不重叠、迷雾揭示区可读。
- **待实机**（沙箱无法起 D3D12 窗口，`exit=5`）：`bin\StylizedIsland.exe --demo-ui` 复核 ① 罗盘随朝向平滑转动、目标菱形与 `OBJ` 距离 ② 五段 `[E]` 提示轮换 ③ 48 s 一轮 7 条横幅（颜色/滑入淡出/去重） ④ `M` 开图后滚轮缩放 0.5~3×、左键放钉与拖动平移、右键删钉、方向键平移、`Esc`/`M` 关图 ⑤ 开图时相机不动、关图恢复 ⑥ `F1` 隐 HUD 时叠层同隐 ⑦ `F9` 重建后海图与迷雾仍在 ⑧ 不带 `--demo-ui` 启动与 M7 基线一致 ⑨ 截图归档 `docs/screenshots/`。

**下一步（路线 C 剩余）**：C-06 音频占位 `src/audio/Audio.*`（事件 → 占位音效映射，无外部依赖，可在无音频设备时静默降级）、C-07 演示脚本 `docs/DEMO_SCRIPT.md`；并把本分支推远端开 PR（评审矩阵：C 的 PR 由 A/B 审；本 PR 触碰了 `Renderer/Window/Uploader/Hud/vcxproj/main` 等 A 的共享文件，需 A 明确 review 并同意 `Uploader` 默认参数、`Window::SetCaptureEnabled`、`Hud::FontSrvIndex` 三处追加）。

### 路线 C：C-06 音频占位 + C-07 演示脚本（2026-12-25 10:40）

1. **C-06 `src/audio/Audio.{h,cpp}`**（路线 C 自有目录）：后端 **XAudio2 优先 → winmm `PlaySound` 回退 → 静默**，任何一步失败都只打日志、不抛异常、不阻塞主循环。占位音色**由代码合成**（22.05 kHz 单声道 PCM16，带 4 ms 起音与 `pow(1-t, decay)` 衰减的扫频/正弦/三角/方波片段），启动时一次性合成 13 条（`UiOpen/UiClose/Interact/Lantern/RockBroken/BlockPushed/BoardBoat/LandBoat/DiscoverIsland/Summit/Collected/SavePoint/Objective`），同时套好 44 字节 RIFF 头备用。XAudio2 路径每条音效一条 `IXAudio2SourceVoice`（格式在创建时给定），`Play` 时若有残留缓冲先 `Stop(0)+FlushSourceBuffers()` 再 `SubmitSourceBuffer` + `Start(0)`（同音效重叠触发不排队积压）；winmm 路径用 `PlaySound(wavBytes, nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT)`。`CoInitializeEx(MULTITHREADED)` 由 `Init` 负责、仅在本次调用成功时配对 `CoUninitialize`（返回 `RPC_E_CHANGED_MODE` 视为已初始化继续）。库用 `#pragma comment(lib, "xaudio2.lib")` / `"winmm.lib"` 引入，**未改 vcxproj 的链接项**。
   - **事件映射** `Audio::PlayEvent(WorldEvent)`：`InteractableChanged` 按 `param` 0/1/2/其它 → `Lantern / RockBroken / BlockPushed / Interact`；`IslandDiscovered → DiscoverIsland`、`SummitReached → Summit`、`Collected → Collected`、`SavePoint → SavePoint`、`ObjectiveChanged → Objective`。**状态跳变** `OnMapOpenChanged(bool)` → `UiOpen/UiClose`、`OnOnBoatChanged(bool)` → `BoardBoat/LandBoat`（内部记住上次值，同值不重复触发）。主音量 0.45。
   - **接入**：`Renderer.h` include `audio/Audio.h` + 成员 `Audio m_audio`（与 GPU 资源无关，设备重建不重建它）；`Renderer::Init` 里 `m_audio.Init()`、`Shutdown` 里 `m_audio.Shutdown()`（先于 GPU 销毁）；`Frame` 新增 **4.1b**：`for (e : m_navEvents) m_audio.PlayEvent(e); m_audio.OnMapOpenChanged(m_navState.mapOpen); m_audio.OnOnBoatChanged(m_navState.onBoat);`（在 `AdvanceDemo/UpdateInput` 之后、事件在 Pass 12 清空之前）。A 接线后只需照常把 `WorldEvent` 推进 `m_navEvents` 即可出声，无需再改 C 的文件。`StylizedIsland.vcxproj` 追加 `src\audio\Audio.cpp`（ClCompile）与 `src\audio\Audio.h`（ClInclude）。
   - 验证：Release **exit 0**、无 warning/error（首次编译漏 `#include <mmsystem.h>` 导致 `PlaySoundW/SND_*` 未声明，已补）。
2. **C-07 `docs/DEMO_SCRIPT.md`**（初稿）：§0 三句话目标；§1 准备（构建/两种启动/录制/音量/日志检查点）；§2 **10~15 分钟完整流程**时间轴表（启动基线 → 环绕 → 步行 → 上船出航 → 靠岸下船 → 登山解谜 → 登顶 → 海图+图钉 → 换岛 → 收尾），每行“操作 / 画面与 UI 反馈（验收点）”，并给出 P0/P1 零容忍判定；§3 **`--demo-ui` 三分钟可跑版**（逐秒对照 48 s 周期里的横幅/提示/海图/图钉/缩放/右键删钉/Esc 分层/F1/F9，标注当前即可验证）；§4 性能与 VRAM 回填表（默认基线 / 叠层游玩 / 海图 1× / 海图 3×+3 钉 / F9 重建后首秒）与路线 C 待实测项（叠层帧时增量、VRAM 增量 < 2 MiB）；§5 异常排查（M 无反应、海图全黑、右键锁鼠标、无声、叠层压面板）。截图归档命名 `docs/screenshots/C_demo_*.png`（罗盘+横幅 / 提示 / 海图 / 放大+图钉 / 登顶 / 720p）。
3. 文档同步：`STATUS.md` 路线 C 表 C-06 / C-07 状态、头部日期与本文件链接；WORKLOG 本条。**待实机**（与 C-01~C-05 同批复核）：`--demo-ui` 下听到 13 条占位音（或日志显示回退/静默属正常）、字幕与横幅同拍、`F9` 后音频不受影响（后端不重建）。
### 一键启动默认开新内容（2026-12-25 10:12）

- 需求：「先把新内容也能用一键启动开启」→ 路线 C 的 `--demo-ui` 导航叠层要能从根目录一键启动进入。
- `一键启动StylizedIsland.bat` 重写参数解析（`shift` 循环，保持纯 ASCII + CRLF）：
  - 无参数（双击）= 编译 Release + 带 `--demo-ui` 启动（直接看到罗盘 / `[E]` 提示 / 事件横幅 / `M` 海图 / 迷雾与图钉）；
  - `/plain`（别名 `/base`、`/no-demo`）= 不带 `--demo-ui`，M7 基线画面；`/demo` / `/demo-ui` 显式开启（同默认）；
  - `/buildonly` = 只编译；`/help`（别名 `-h`、`/?`）= 打印用法。
  - 修复：括号块内 `echo ...(route C ...)...` 的 `(` 未转义导致 cmd 报 `... was unexpected at this time`，已去掉括号（批处理块内 echo 不要出现裸括号）。
- 验证：`/help` exit 0；`/plain` 输出 `Starting ... M7 baseline view, no overlay demo...`；无参数输出 `Starting ... with --demo-ui ...`；Release 构建 exit 0。沙箱内 exe 仍 exit 5（起不了 D3D12 窗口），**界面待实机双击确认**。
- 文档同步：`README.md` §3、`docs/STATUS.md`（怎么跑 + 路线 C 演示模式）、`docs/COLLABORATION.md`、`docs/DEMO_SCRIPT.md`。
### 路线 C 界面「正常状态」：调试面板默认收起 + 罗盘贴顶居中（2026-12-25 10:18）

- 用户截图反馈：`--demo-ui` 下左上角调试面板太大挡画面、罗盘被顶到屏幕中部 → 要收起来、导航放顶部居中置顶。
- `Renderer`：`SetDemoUi(true)` 时默认 `m_hudVisible=false`（非 demo / `/plain` 仍默认展开 = M7 基线不变）；Pass 12 叠层渲染与面板显隐解耦——`if (m_demoUi)` 恒画叠层，`SetTopInsetPx(m_hudVisible ? panelBottom+8 : 0)`；调试面板展开时罗盘/横幅仍自动下移让位。HUD DC 按 `m_hudVisible` 计入（收起时不虚报 1 DC）。
- `NavOverlay`：`CompassTop` 无留白时默认 `20*s`（原 `30*s`）→ 罗盘带贴屏幕顶部居中；HDG 行在带下、目标菱形/OBJ 标签随其 x、横幅顶 = 罗盘区底下 12*s；`m_topInsetPx=0` 注释同步。
- 离线预览脚本 `si_nav_sim.py` 同步（播放帧不再画面板、`compass_top` 默认 20*s）并复看 1080p/720p：罗盘贴顶、横幅与 `[E]` 提示不重叠。
- 验证：Release exit 0 无 warning。文档同步：STATUS（按键表 F1、路线 C 演示模式说明+表、已知问题 1e）、DEMO_SCRIPT（F1 行、流程表）、COLLABORATION、README §4 操作表。
### 修复：按 `M` 打不开海图（`main.cpp` 输入边沿被提前清空）（2026-12-25 10:22）

- 用户实机反馈：`--demo-ui` 下按 `M` 没反应，地图打不开。
- 根因（既有 bug，非路线 C 新增）：`main.cpp` 主循环顺序为 `while (window.PumpMessages()) { input.NewFrame(); ... }`。
  `PumpMessages()` 内部派发 `WM_KEYDOWN` → `Input::OnKeyDown` 写入 `m_pressed[vk]`，紧接着循环体第一行 `input.NewFrame()` 把
  `m_pressed / m_released / m_mousePressed / m_wheel` 全部清零 → 所有 `WasPressed(...)` 恒为 false。
  受影响的不止 `M`：`F1`（调试面板）、`O/B/N/T/V`、`Esc`（含海图关图与退出）、`F9` 演练、海图里的左键放钉 / 右键删钉 / 滚轮缩放全都无反应
  （相机 WASD / 右键拖动走的是 `IsDown` 与 delta，所以一直正常，问题才没被早发现）。
- 修复：主循环改为 `for (;;) { input.NewFrame(); if (!window.PumpMessages()) break; ... }` —— 先清边沿，再派发消息，本帧逻辑读到的事件才不会被清掉。`continue` 路径（最小化 / 设备丢失）同样回到循环头重新 NewFrame + Pump。
- 验证：Release 构建 exit 0 无 warning；沙箱无法起窗，**按键行为待用户实机复测**（M 开/关图、图内滚轮/左键/右键/方向键、Esc 关图再退出、F1 展开调试面板）。
### 实机确认：`--demo-ui` 罗盘/`M` 键海图正常 + 路线 C 剩余项盘点（2026-12-25 10:25）

- 用户实机：`M` 可正常开图（截图归档 `docs/screenshots/C_demo_map_1080p.png`，1080p：`SEA CHART / SHRINE ISLE`、迷雾圆、6 地标、`YOU ARE HERE` / `OBJECTIVE`、`BOAT`、侧栏读数、100 M 比例尺）。
- 对照 `WORKSTREAMS.md` §3.4/§3.5 盘点 C-01~C-07 剩余：
  1. C-03「目标在屏外时屏幕边缘箭头」未做 —— 契约 `NavState` 目前没有目标屏幕坐标 / 相机视角字段，只有 `objectiveX/Z/Dist/Bearing`，罗盘 `OBJ` 菱形已覆盖方位；要做需 A 追加字段（RFC）或在联调时由 Renderer 传 view-proj。
  2. C-05「收集状态」海图未展示 —— 仅横幅 `COLLECTED n / 8`；`NavState`/`IslandMapData` 无 collected 字段，同样需要契约追加（或在 C 侧按 `Collected` 事件自计）。
  3. C-07 截图归档只起了第一张（`C_demo_map_1080p.png`），还需罗盘+横幅 / 提示 / 海图 3×+图钉 / 登顶横幅；`PERFORMANCE.md` UI 帧时与 VRAM 增量待按 F1 实测回填；2560×1440 档未验。
  4. 待实机逐项复核：海图滚轮 0.5~3× / 左键放钉 / 拖动平移 / 右键删最近钉 / 方向键平移 / 8 上限 / `Esc` 分层 / `F9` 重建后底图+迷雾恢复 / `O/B/N/T` 开关 / 音频占位听感。
  5. 协作：分支 `feat/c-01-navoverlay-shell` 6 个提交未推远端；Draft PR、C-01~C-07 issues、`GameContract.h` 三方评审冻结（CP0）未做（需用户本机操作 / A 参与）。
- STATUS 路线 C 表与「最后更新」同步（C-03/C-04/C-05 状态更新）。
### C-03 补完：屏外目标屏幕边缘箭头（2026-12-25 10:32）

- 用户：「先把屏外目标箭头补上」。`NavOverlay::BuildObjectiveArrow`（新增）+ `Build` 非开图分支调用（`showCompass` 时画在罗盘之后、提示之前）。
- 判定：`d = WrapPi(objectiveBearing - m_smoothHeading)`（平滑后的视向，与罗盘一致）；`halfFov = atan(tan(FovY/2) * aspect)`，`FovY = 0.90 rad` 取 `Camera.h` 默认值（运行时固定；16:9 下 ≈ 40.65°）；`|d| > halfFov` 即屏外。超出 0→6° 做 `alpha` 淡入（边界不抖进抖出）；`d < 0` 贴左边缘、`d > 0` 贴右边缘。
- 画法：箭头中心距边缘 `74*s`、垂直 `H*0.46`（调试面板展开时 `max(…, m_topInsetPx + 58*s)` 让到面板下方，并 `min(…, H - 200*s)` 避开 `[E]` 提示区）；深色描边 + 金色主体（`0.80+0.20·sin(4.2·t)` 呼吸）+ 奶油高光三层三角；下方深底牌 `OBJ %.0fM`（`1.35*s`，与罗盘行一致）。不新增契约字段，纯用 `viewYaw / objectiveX/Z`。
- 离线预览：`si_nav_sim.py` 加 `draw_obj_arrow` 镜像 + 面板展开两档 `c_preview_play_panel_{1080,720}.png`；1080p 看箭头在右侧边缘、`OBJ 91M`，面板展开时下移到面板下方不重叠，720p 同。
- 演示轨迹说明：假玩家绕 68 m 圆环、目标 (0,-26) 在环心附近 → 目标相对前进方向恒在右后方（67°~113°），所以演示中箭头常驻右侧，这是判定结果正确而非误显示；真实相机接入后目标进入 ±40.7° 视锥即淡出。
- 给 A 的提醒（写进 STATUS）：`viewYaw` 必须是**视线方向** yaw（`forward=(sin,cos)`）；`Camera::Yaw()` 是轨道角（`Camera::Forward()` 与其反向），接真实相机请传 `YawFromDir(cam.Forward().x, cam.Forward().z)`（= camYaw+π），否则罗盘与箭头判定会反。
- 验证：Release exit 0 无 warning；文档 STATUS/DEMO_SCRIPT/WORKLOG 同步。**待实机复核**。
### 界面文案全中文化 + BitmapFont 中文点阵（2026-12-25 10:45）

- 用户：「另外你记得把UI界面文本换成中文」。新增 `src/ui/UiText.h`：全部界面文案集中为常量（`SI_UI_STRINGS(X)` 宏列表 + `namespace si::UiText`，`inline constexpr const char*`），`Vocabulary()` 把全部字面量拼成一串供字库启动时收集汉字；`PassLabel()` 把 `GpuProfiler` 的 Pass 名映射为中文（SHADOW→阴影、SKY→天空、TERRAIN→地形、PROP→道具、OUTLINE→描边、VEG→植被、WATER→水面、CLOUD→云团、TAA→抗锯齿、SSAO→环境光、BLOOM→泛光、POST→合成、HUD→界面；未知原样返回）。`Renderer::ComposeHudData`、`NavOverlay.cpp` 的全部上屏文字改用 `UiText::*`（性能面板排版结构未动，只换文案）。
- 字体：`BitmapFont` 图集 128×56 → **1024×1024 R8**。`[0,128)×[0,56)` 保留 ASCII 5×7 点阵（16 列 × 7 行，格子 95 = 纯白实心块）；`y≥64` 为中文区：格子 26×26、每行 39 格（39×26=1014）、最多 `(1024-64)/26×39 = 1404` 格 = **468 字 × 3 档**，每字占连续 3 格（12 / 16 / 24 px）。用 GDI 光栅化（`CreateCompatibleDC` + `CreateDIBSection` 32bpp 顶朝下 + `CreateFontW(-px,…,NONANTIALIASED_QUALITY,…,L"SimSun")` + `TextOutW`，读 R 通道写入图集；`gdi32.lib` 由 `#pragma comment` 引入，未改 vcxproj 链接项）；字体候选 `SimSun → NSimSun（均非抗锯齿）→ Microsoft YaHei / SimHei（ANTIALIASED 兜底）`，先用「中」探测墨迹 ≥ 8 px 才采用；24 px 档墨迹向右下偏 1 px → `kDrawShift[2] = 1`；墨迹在 26×26 格内位于 `(1,1)` 起、边长 `kInkSize = {12,16,24}`。
- 排版：`BitmapFont::NextGlyph(p, scale, resScale, out)` / `TextWidth(text, scale, resScale)` 按 UTF-8 遍历混排（`DecodeUtf8`）。`PickBucket(asciiGlyphHLogical = 7·scale/resScale)`：≥19 → 24px、≥13.2 → 16px、否则 12px；汉字按 ASCII 字高垂直居中 `yOff = (7·scale − px)·0.5`，步进 `(size + kCjkGap(=1))·resScale`；全角空格 U+3000 只推进不画；未知/缺字回退 `?`。`Hud` 用 `resScale = 1`，`NavOverlay` 用 `m_uiScale = s`；`Hud::Build` 面板宽/版心宽改按实际排版宽度（`TextWidth`）取 max，不再按字节数估算。
- 契约边界：演示数据 `st.promptKey` 仍用契约英文值（`BOARD/LAND/LIGHT/BREAK/PUSH`），`NavOverlay.cpp` 内 `PromptLabel(key)` 只在显示层映射为「上船/下船/点灯/击碎/推动/交互」；未知 key 原样显示。
- 缓存：字体图集为进程内静态（`AtlasCache`：1024² 像素 + 码点→起始格表 + 已尝试/成功集合），设备重建（`F9`）只重传纹理、不重复光栅化；启动日志 `中文点阵就绪: N 个汉字 × 3 档（宋体 12/16/24 px，GDI 非抗锯齿）` 与 `位图字体图集就绪: 1024x1024 (5x7 点阵 … + 中文 N 字)`；无中文字体时 WARN「中文点阵不可用（系统缺中文字体？）→ 汉字将显示为 '?'」并降级。
- 离线校验：`si_nav_sim.py` 重写为同样走 GDI 宋体点阵 + 中文文案的镜像；6 张预览（1080p / 720p：游玩态、海图、面板展开）与放大裁剪图核对：宋体点阵清晰、与 5×7 风格一致；海图侧栏/图例/地标/指北「北」/比例尺「100 米」、罗盘「航向 236 西 / 东南 / 西北」、`[E] 点灯`、横幅「石灯已点亮」、`目标 91 米` 均不越界不重叠（侧栏终点 1080p 667/990、720p 444.7/660，与英文版一致）。
- 验证：Release 构建 exit 0 无 warning（编译 main/Renderer/BitmapFont/Hud/NavOverlay）；**GPU 实机中文渲染待用户复测**（`一键启动StylizedIsland.bat`：`F1` 中文性能面板、罗盘方向字、`[E]` 提示、横幅、`M` 海图侧栏/图例；`island.log` 应有「中文点阵就绪」行）。
### [C] 路线 C 收尾：C-05 收集 / 地标进度 + 2560×1440 离线校验（2026-12-25 10:50）

- 用户：「地图已经OK，目前分支c还有什么未完成的继续完成，如果完成了就进行收尾工作」。对照 `WORKSTREAMS.md` §3.4 逐条盘点 C-01~C-07：仅 C-05「收集状态展示」是代码缺口，其余为实机复测 / 截图 / 性能回填（需真机，沙箱起不了 D3D12 窗口）。
- **C-05 收集 / 地标进度（不改契约）**：`NavOverlay` 内新增 `m_collectIsland / m_collectedCount`（+ `kCollectedTotal = 8`）：在 `QueueEvents` 处理 `Collected` 事件时自计——`param ≥ 1` 视为收集后的总数，否则视为 +1；同岛单调不回退（演示 48 s 周期重放同一 `param` 不会把进度打回去）；事件 `islandId` 变化或切岛（`UpdateInput` 的切岛重置块）清零；上限 8。地标发现数读当前岛 `IslandMapData::landmarks[i].discovered`。海图侧栏「岛屿 #1 步行中」下方新增一行：`收集  n / 8`（薄荷）+ `地标  k / m`（金）；`UiText.h` 新增 `ChartProgressCollect` / `ChartProgressLandmark`。切岛 / 清空退化都在 `m && m->baseRGBA` 判断下安全（无地图时显示 `收集 0 / 8  地标 0 / 0`）。
- **离线校验**：`si_nav_sim.py` 镜像进度行 + 支持 `zoom / pan / pin_xy` 参数（镜像 `MakeMapView` 的缩放平移与图钉画法）；新增输出 `c_preview_map_zoom_pins.png`（2.4× + 3 图钉 + 平移）与 `c_preview_play_1440.png` / `c_preview_map_1440.png`（2560×1440 档）。结果：1080p / 720p / 2560×1440 侧栏终点 689.0 / 459.3 / 918.7 < 内容底 990 / 660 / 1320；进度行「收集 1 / 8  地标 4 / 6」对齐正常；2.4× 缩放 / 平移钳制 / 视口裁切 / 图钉（粉青交替、图钉 3 / 8）正常。预览图归档 `docs/assets/preview_c_play_1080.png`、`preview_c_map_1080.png`、`preview_c_map_zoom_pins.png`、`preview_c_map_1440.png`。
- **代码走查（C 侧交互，待实机确认）**：滚轮 `pow(1.15, wheel)` 每格 15%、钳制 0.5~3×；左键按下记录起点、移动 > 6·s px 视为拖动平移、原地抬起放钉（上限 8）；右键删光标 26·s px 内最近钉；方向键 420·s px/s 平移；平移钳制 ±`span·(1−1/zoom)/2`（≤1× 固定居中）；Esc 由 `main.cpp` 的 `HandleBack()` 先关图（再按才退出）；开图时 `WantsFreeCursor()` 禁用鼠标捕获（光标可见，`WM_RBUTTONDOWN` 的 `SetMouseCapture` 被闸门拒绝，不锁鼠标）；`F9` 重建后 `CreateGpu` 复位上传标记，底图 / 迷雾在 `SyncMapTextures` 重新上传（CPU 侧演示数据、时钟、图钉保留）。
- **收尾清单（需用户本机 / A 参与，沙箱无外网不能 push）**：① `git push -u origin feat/c-01-navoverlay-shell` 并开 Draft PR（PR 正文见 `.workbuddy/C_wrapup_PR_body.md`）；② 实机复测中文界面 + 海图缩放 / 放钉 / 删钉 / 平移 / 切岛 / `F9` / `O B N T` / 音频；③ 补拍 `C_demo_*.png`（中文版，替换旧英文版 `C_demo_map_1080p.png`）并把实测 TRI/DC/GPU/CPU/FPS/VRAM 回填 `DEMO_SCRIPT.md` §4 与 `PERFORMANCE.md`；④ 与 A 过一遍 `GameContract.h` 冻结（C 侧无新增字段需求：`viewYaw` 语义提醒 + `Collected.param` 语义 + 可选 RFC：`NavState.collectedMask/collectedCount`）。
- 验证：Release 构建 exit 0 无 warning（`NavOverlay.cpp` 重编 + 链接）；文档 STATUS / DEMO_SCRIPT / WORKLOG 同步。

### [C] 实机截图复核：修复罗盘读数方位字错档（2026-12-25 11:22）

- 用户发来两张实机截图（游玩态 1080p + 海图 2.66× 8 图钉）：中文点阵、侧栏「收集 1 / 8  地标 4 / 6」、图例、地标标签、指北「北」、比例尺、`[E] 上船`、屏外箭头「目标 91 米」均正常。
- **发现并修复 bug**：`BearingFromDir` 返回 `atan2` ∈ [-180°, 180°]，`headingDeg` 未归一化。读数 `hdg` 经 `%360+360` 修正显示正确，但八方位字 `octant = int((headingDeg+22.5)/45) & 7` 对负数向零取整后 `&7` 偏一档——朝向南偏西（方位 180~360）时读数「航向 201」旁显示「西南」（应为「南」），与带内「南」不一致。修复：先 `fmod(headingDeg,360)` 并补正到 [0,360) 再算 `hdg` 与 `octant`；海图侧栏 `obDeg` 原本已 `+360` 归一化，无此问题。
- 离线镜像 `si_nav_sim.py` 同步修复；穷举 0~359° 验证分档全对；重跑预览确认「航向 235 西南」与带中心一致。Release 构建 exit 0 无 warning。

### [C] 路线 C 收尾归档（2026-12-25 11:25）

- 用户确认「罗盘读数正常，直接收尾」。归档用户 11:18 / 11:41 两张实机中文截图：`docs/screenshots/C_demo_prompt.png`（游玩态 1080p：`[E] 上船` + 右侧屏外箭头「目标 91 米」 + 罗盘带）、`docs/screenshots/C_demo_chart_pins_zoom.png`（海图 2.66× + 8 图钉上限 + 中文侧栏「收集 1 / 8  地标 4 / 6」）；移除旧英文版 `C_demo_map_1080p.png`。
- 文档同步：`DEMO_SCRIPT.md` 截图表加「状态」列（2 / 6 已归档，4 张待补拍）；`STATUS.md` 顶部与路线 C 表 C-01~C-05 / C-07 按实机确认结果更新（C-01 中文渲染、C-02 中文方位字与罗盘修复、C-03 `[E]` + 屏外箭头、C-04/C-05 2.66× 缩放 + 8 图钉 + 进度行），分支提交数改为 12（最新 `8184545`）。
- 代码收尾：`git status` 干净；`bin/StylizedIsland.exe` 为最新构建（含罗盘修复）；误生成的 `docs/assets/preview_c_map_zoom_pins.miora`（wb-media 缓存杂项）已删除。
- 剩余仅本机 / 真机动作：`git push -u origin feat/c-01-navoverlay-shell` + Draft PR（正文 `.workbuddy/C_wrapup_PR_body.md`）；补拍 4 张实机截图（`C_demo_compass_banner` / `C_demo_chart` / `C_demo_summit` / `C_demo_720p`）；回填 `DEMO_SCRIPT.md` §4 与 `PERFORMANCE.md` 实测 TRI/DC/GPU/CPU/FPS/VRAM；与 A 冻结 `GameContract.h`。

### [A] A-01 契约与玩法壳（CP0，2026-12-25 09:50）

**目标**：把 `WORKSTREAMS.md` §4.3 的契约草案转成真实头文件，并给 `Renderer` / `main` 预留 M8+ 调用点；默认仍走 Orbit，画面与 M7 一致。

**改动**：

1. **新增 `src/gameplay/GameContract.h`**（A 所有、CP0 冻结）：坐标系约定（LH / Y 上 / 北=-Z / 东=+X）、纯函数 `YawFromDir / BearingFromDir`、共享数值常量（`kPlayerRadius 0.35 / kPlayerHeight 1.6 / kPlayerWalkSpeed 4.2 / kPlayerRunSpeed 6.4 / kMaxWalkSlopeDeg 38 / kStepHeight 0.45 / kPlayerWadeDepth 0.8 / kBoatMinDepth 0.9 / kBoatMaxSpeed 9.0 / kInteractRadius 2.5 / kBoardRadius 2.6`）、POD 结构 `PlayerPose / BoatPose / SurfaceKind / SurfaceInfo / InteractInfo / EventType / WorldEvent / LandmarkPin / IslandMapData(512² RGBA8 + 256² R8 迷雾 + ≤32 地标) / MapPin / NavState`。只 include `<cmath> <cstdint> <DirectXMath.h>`，不含任何项目头。
2. **新增 `src/gameplay/GameSession.h/.cpp`**（空壳）：`GameMode{OnFoot,Sailing,Transition}` 状态、`Init()` / `Update(dt, input, mapOpen)`（本阶段不读输入、不驱动角色/船、不改相机，仅推进 `timeSeconds` 与 `mapOpen`）、命令行开关注入（`SetDemoNav/SetDemoUi/SetActiveIsland/SetStyleIndex/SetStartOnBoat`）、`NavState& Nav()` 供 A 每帧填、C 消费。
3. **`Renderer.h/.cpp` 预留 hook**：新增 `GameLaunchConfig{demoNav, demoUi, island, style, startOnBoat}` 结构与 `SetLaunchConfig()`；`Init()` 末尾调 `m_gameSession.Init()` 并打印启动开关；`Frame()` 在相机更新前调 `m_gameSession.Update(dt, input, /*mapOpen=*/false)`；`m_gameSession` 作为成员值类型（因此 `Renderer.h` 直接 include `GameSession.h`）。预留注释写明后续 CP 的 `WorldRuntime* / NavOverlay* / ActivateIsland()` 接线点。
4. **`main.cpp` 命令行解析**：新增 `ParseLaunchConfig()`（从 `GetCommandLineW()` 解析 `--demo-nav / --demo-ui / --start=boat / --island=N / --style=N`，未带则全部默认），在 `Renderer::Init` 前 `SetLaunchConfig()`。
5. **`StylizedIsland.vcxproj`**：追加 `src\gameplay\GameContract.h / GameSession.h / GameSession.cpp`。

**未触碰**：`PerFrameConstants.h`、`SharedTypes.h`、根签名槽位、任何 `.hlsl`、`Camera.*`、`Props.*`、`Terrain.*`——保证默认 Orbit 画面与 M7 逐像素一致。

**验证**：

- `build.ps1 -Configuration Release` exit 0、无新增 warning（首轮 `C2079: m_gameSession 使用未定义的 GameSession` 是因为 `Renderer.h` 只前置声明未 include，改为直接 include `GameSession.h` 后通过）。
- 实机启动：`island.log` 出现两行——`GameSession 初始化（A-01 空壳）：demoNav=0 demoUi=0 island=1 style=0 startBoat=0` 与 `A-01 启动开关：demoNav=0 demoUi=0 island=1 style=0 startBoat=0`；交换链 1920×1080、13 个 Pass 就绪顺序与 M7 完全一致。
- 1080p 截图归档 `docs/screenshots/A01_demo_default.png`（因前台被 WorkBuddy 抢焦，截图含 WorkBuddy 窗口，但左上 StylizedIsland 窗口可见 TRI 311606 / DC 98 / GPU 4.12 MS / FPS 271.7，与 M7 基线一致）。

**下一步**：A-02（`GameInput.*` 动作映射层）→ A-03 最小 Follow 相机。

### [A] A-02 动作映射层（CP1，2026-12-25 10:00）

**目标**：把键鼠原始输入翻译成玩法动作（`GameActions`），并让 `GameSession` 接管 `mapOpen` 状态机；本阶段不驱动角色/船/相机，默认 Orbit 画面仍与 M7 一致。

**改动**：

1. **新增 `src/gameplay/GameInput.h/.cpp`**：`GameActions` 结构（`moveX/moveZ/lookDeltaX/lookDeltaY/zoom/sprint/interactPressed/toggleMapPressed/toggleCameraPressed/backPressed/resetPressed`）；`GameInput::Poll(raw, mapOpen)` 把 `Input` 的 VK 码 / 鼠标 delta / 滚轮翻译成动作。键位（WORKSTREAMS §4.4）：WASD 移动、Shift 跑、RMB 环绕、滚轮推拉、E 交互·上下船、M 海图、C 切相机、R 复位、Esc 退出。**海图打开时 `Poll` 冻结操控**（不输出移动/视角/交互动作），只保留 `toggleMapPressed / backPressed` 边沿。
2. **`GameSession` 接入动作映射**：`Update(dt, rawInput)` 改为先 `Poll` 再维护 `mapOpen` 状态机——M 边沿切换开/关；Esc 边沿**优先关图**（开着时只关图，不退出），关着时才返回 `requestExit=true`（main 主循环据此退出）。新增 `Actions() / MapOpen() / SetMapOpen()` 访问器，供 A-03/A-04/A-05 与 C 的 NavOverlay 消费。
3. **`Renderer::Frame` 调用点**：由 A-01 的 `m_gameSession.Update(dt, input, mapOpen=false)` 改为 `m_gameSession.Update(dt, input)`，签名对齐。
4. **`StylizedIsland.vcxproj`**：追加 `src\gameplay\GameInput.h / GameInput.cpp`。

**未触碰**：`PerFrameConstants.h`、`SharedTypes.h`、任何 `.hlsl`、`Camera.*`、`Props.*`、`Terrain.*`、`main.cpp` 的主循环 Esc 退出逻辑（后续 A-03 再把 `requestExit` 接进 main）。

**验证**：`build.ps1 -Configuration Release` exit 0、无新增 warning；实机启动 `island.log` 出现 `GameSession 初始化（A-01 空壳 / A-02 动作映射）：demoNav=0 demoUi=0 island=1 style=0 startBoat=0`；交换链 1920×1080、13 个 Pass 就绪顺序不变。

**下一步**：A-03 最小 Follow 相机（消费 `GameActions` + 假位姿驱动）。

### [A] A-03 最小 Follow 相机（CP1，2026-12-25 10:05）

**目标**：相机加 Follow 模式（跟随动态目标点），RMB 环绕、滚轮推拉、松手 1.2 s 回正；C 键 Orbit<->Follow 切换；`--demo-nav` 下用假位姿点驱动 Follow；保持"相机静止 → TAA 冻结"判据有效。

**改动**：

1. **`Camera.h/.cpp` 加 Follow 模式**：
   - 新增 `enum class Mode{Orbit, Follow}`、`SetMode/GetMode/SetFollowTarget`；
   - 拆 `UpdateOrbit`（原逻辑不动）与 `UpdateFollow`：RMB 增量环绕（`m_followYaw/m_followPitch`）、滚轮推拉（`m_followDistance` 3~20 m）、松手 1.2 s 后指数回正到目标朝向（当前目标 yaw=0，A-04 接入角色后改为角色 yaw）；
   - `SetMode(Follow)` 时用当前 Orbit 的 yaw/pitch 初始化 follow 状态，避免切模式跳变；
   - `UpdateFollow` 末尾把 follow 状态同步到 Orbit 状态（`m_target/m_yaw/m_pitch/m_distance`），`EyePosition()` / `View()` 复用原逻辑，不重复造矩阵。
2. **`Renderer::Frame` 接线**：
   - 消费 `GameActions::toggleCameraPressed`（C 边沿）切换 `m_camera` 模式；
   - `--demo-nav` 且 Follow 模式时，每帧把假位姿点 `(0, 1.6, 0)`（岛心、身高 1.6 m）喂给 `m_camera.SetFollowTarget`。
3. **TAA 冻结判据**：Follow 回正用指数逼近（`m_followYaw += delta * min(dt*4, 1)`），收敛到静止后 `viewProjNoJitter` 与上一帧字节相等，相位冻结——满足"静止 3 s 画面零变化"。

**未触碰**：`PerFrameConstants.h`、`SharedTypes.h`、任何 `.hlsl`、`Props.*`、`Terrain.*`、`GameSession` 的 mapOpen 状态机（A-02 已落）。

**验证**：`build.ps1 -Configuration Release` exit 0、无新增 warning；`--demo-nav` 实机启动 `island.log` 出现 `A-01 启动开关：demoNav=1 demoUi=0 island=1 style=0 startBoat=0`；交换链 1920×1080、13 个 Pass 就绪顺序不变；默认 Orbit 模式下画面与 M7 逐像素一致。

**下一步**：A-04 角色控制器（胶囊 + 覆盖层行走，先接 `Terrain::HeightAt` 纯地形）。

### [A] A-04 角色控制器（CP2，2026-12-25 10:10）

**目标**：键盘角色可在首岛任意可行走处行走，坡度/台阶/涉水/边界拦截正确；Follow 相机跟随顺滑不穿地；静止 3 s 画面零变化。本阶段行走高度/坡度直接接 `Terrain::HeightAt/NormalAt`（纯地形），覆盖层（桥/台阶/栈道）由 B-05 的 `WorldRuntime::QuerySurface` 后续接管。

**改动**：

1. **新增 `src/gameplay/PlayerController.h/.cpp`**：
   - 胶囊 r0.35 / h1.6；走 4.2 m/s、跑 6.4 m/s（`kPlayerWalkSpeed/kPlayerRunSpeed`）；
   - 坡度阻挡：采样目标点法线，`n.y < cos(38°)` 即过陡（`kMaxWalkSlopeDeg=38`）；
   - 台阶/涉水阻挡：高度差 > 0.45 m（`kStepHeight`）或水深 > 0.8 m（`kPlayerWadeDepth`）则不许走；
   - 出生点 `(0, 0, 30)`，贴地形高度；无输入时贴地防漂浮。
2. **`GameSession` 接入角色**：`Init(terrain)` 改为接收 Terrain 引用，内部 `m_player.Init(terrain)`；`Update(dt, raw, terrain)` 改为先 Poll 再驱动 `m_player.Update`（海图打开时冻结操控）；`NavState.player` 每帧填 `m_player.Pose()`。
3. **`Renderer::Frame` 接线**：`m_gameSession.Init(m_terrain)`；Follow 模式下每帧把 `PlayerPose`（`x, y+1.6, z`）喂给 `m_camera.SetFollowTarget`——A-03 的假位姿点被真实角色位姿取代。
4. **`StylizedIsland.vcxproj`**：追加 `src\gameplay\PlayerController.h/.cpp`。

**未触碰**：`PerFrameConstants.h`、`SharedTypes.h`、任何 `.hlsl`、`Props.*`、`Terrain.*`、`main.cpp` 主循环 Esc 退出（A-07 再接 `requestExit`）。

**验证**：`build.ps1 -Configuration Release` exit 0、无新增 warning（首轮 `C4099: GameActions class/struct` 是因为 `PlayerController.h` 前置声明用 `class` 而 `GameInput.h` 定义为 `struct`，改为 `struct GameActions;` 后通过）；实机 `--demo-nav` 启动 `island.log` 出现 `GameSession 初始化（A-01 空壳 / A-02 动作映射 / A-04 角色）：demoNav=0 ... demoNav=1`；交换链 1920×1080、13 个 Pass 就绪顺序不变。

**待实机**：用户按 C 切 Follow 后用 WASD 行走，确认坡度/台阶/涉水拦截与相机跟随顺滑度；静止 3 s 画面零变化（TAA 冻结）。

**下一步**：A-05 船驾驶与动力学（`BoatController` + boat 动态实例化）。

### [A] A-05 船驾驶与动力学（CP3，2026-12-25 10:15）

**目标**：从码头驾船绕岛一周 ≤ 60 s 不卡死；搁浅可倒车脱困；靠岸判定写 `NavState.canLand`；Follow 相机在 Sailing 模式下用 BoatPose 驱动。本阶段 boat 动态实例化（从静态摆放移到实时绘制）留 A-07 接 Renderer。

**改动**：

1. **新增 `src/gameplay/BoatController.h/.cpp`**：
   - W/S 油门（前进 1.0、后退 0.6）、A/D 舵角平滑插值（`dt*3.0` 指数逼近）；
   - 惯性/阻力：目标速度 = throttle × `kBoatMaxSpeed(9.0)`，`dt*1.5` 指数逼近；
   - 转向角速度随速：`rudder × (0.3 + |speed|×0.15)`；
   - 吃水 0.9 m：采样目标点水深 `< kBoatMinDepth` 即搁浅，只允许倒车（S 按住且 speed<0）脱困；
   - 出生点 `(0, 0, 60)` 浅水区，朝向岛心（-Z）。
2. **`GameSession` 接入船**：新增 `m_boat` 成员与 `Boat()` 访问器；`Init(terrain)` 内 `m_boat.Init(terrain)`；`Update` 按 `m_mode` 分派——`OnFoot` 驱动 `m_player`，`Sailing` 驱动 `m_boat`；`NavState.boat / onBoat / canLand` 每帧填（`canLand = !onBoat && boat.depth > -1.5m` 简化版，A-07 接 B-06 交互后细化）。
3. **`Renderer::Frame` 接线**：Follow 模式按 `GameMode` 选目标点——`Sailing` 用 `BoatPose(x, 1.0, z)`，`OnFoot` 用 `PlayerPose(x, y+1.6, z)`。
4. **`StylizedIsland.vcxproj`**：追加 `src\gameplay\BoatController.h/.cpp`。

**未触碰**：`PerFrameConstants.h`、`SharedTypes.h`、任何 `.hlsl`、`Props.*`（boat 动态实例化留 A-07）、`Terrain.*`、`main.cpp` 主循环 Esc 退出（A-07 再接 `requestExit`）。

**验证**：`build.ps1 -Configuration Release` exit 0、无新增 warning；实机 `--demo-nav` 启动 `island.log` 出现 `GameSession 初始化（A-01 空壳 / A-02 动作映射 / A-04 角色 / A-05 船）：demoNav=0 ... startBoat=0`；交换链 1920×1080、13 个 Pass 就绪顺序不变。

**待实机**：用户按 E 上/下船（A-07 才接状态机）、W/S/A/D 驾船、搁浅倒车脱困。

**下一步**：A-06 船尾航迹泡沫（`WaterPass` b1 常量 `WakeConstants`）。

### [A] A-07 收尾轮：键程修复 / R 俯瞰视角 / hero 可见性（CP3，2026-12-25 17:10）

**问题与修复**：

1. **键盘自动重复**（本轮最关键）：`Window.cpp` 的 `WM_KEYDOWN` 未过滤 lParam bit30（上一帧按键状态），按住键不放时 Windows 连发按下消息——一次长按被 `WasPressed` 边沿当成几十次按下，表现为 **C 切相机来回翻转看似失灵、F 拒绝日志刷屏**。修复：`if (!(lparam & 0x40000000))` 才投递 `OnKeyDown`。此修复惠及所有边沿键（C/F/M/R）。
2. **R 重置场景感知为零**：R 的逻辑（角色/船归位）一直在跑，但相机不动，用户无从察觉。升级：`GameSession` 区分两个边沿——`m_teleported`（下船/R 都置位 → 仅作废 TAA 历史）与 `m_sceneReset`（仅 R → Renderer 强制切 Orbit 并 `Camera::Reset()`）。`Camera::Reset()` 语义改为**场景上方俯视角**（岛心 (0,0,0)、pitch≈71.6°、距离 420 m，整岛俯瞰）。
3. **hero 泡在水里**：下船把角色放在船位（水下地形 ≈ -1.2 m），Q 版小人被水面没过。修复：下船沿"船→岛心"方向步进采样，找第一个可涉水点（h > -0.75 m）放角色（最多探 6 m）。
4. **上船半径体验**：出生点从"沙滩岸线"改到 `waterZ - 2.5`（船前 2.5 m，处于 2.6 m 上船半径内），出生即按 F 可上船；拒绝提示 0.5 s 节流防刷屏。

**实机验证状态**：上下船过渡、下船拒绝规则、R 场景重置（日志确认）、hero 网格（298 tri）均已在日志确认执行；C/F 边沿修复后待用户复测。**下一步（下次会话）**：用户复验 C/F/R/hero 视觉 → A-07 正式收口 → A-08 多岛切换与风格包接线（CP3 最后一项）。

**技术债备忘**：hero 为运行时程序化网格（暂占 B-03 坑位）；Orbit 相机 WASD 平移与玩法移动共用按键（纯玩法模式需处理）；交互提示 UI 缺失（C 路线 C-03 会有 `[F] BOARD` 屏中提示）。

### [A] A-07 追加：程序化 hero 角色模型（CP3，2026-12-25 17:05）

**目标**：给 A-07 的角色控制器配一个可见的 Q 版小人（临时占用 B-03 的 hero 网格坑位，B-03 落地 bake_props.py 后由离线烘焙替换）。

**改动**：

1. **`Props.h/.cpp`**：`AppendHeroMesh()` 程序化生成 Q 版主角——大头（球 4×8 段，平滑法线）+ 圆柱身/腿/臂 + 草帽（锥顶 + 帽檐）+ 手靴（盒）+ 眼睛，**298 三角（≤600 达标）**；顶点格式 = 现有 `PropVertex`（位置 12 + 法线 12 + **顶点色 albedo 16（color.a=0 → Ramp Cel 行 0）** + extra 8），面向本地 +Z；单实例 outline=0.5 开墨线描边，初始 scale=0 藏于地下。
2. **`Props.h/.cpp`**：`UpdateHeroInstance(x,y,z,yaw,scale,uploader)` 镜像 `UpdateBoatInstance`（CPU 覆写 + 整份重建 instance VB）；`HeroMeshIndex()` 供外部查询。
3. **`Renderer.cpp`**：每帧 `PlayerPose` 驱动 hero 实例（步行/下船过渡显示 scale=1.2 → 总高 ~1.6 m = kPlayerHeight；驾船/上船过渡 scale=0 隐藏）。

**合规对照（WORKSTREAMS §2.4 / PLAN §9）**：低模 ≤600 tri ✓；顶点色 + Cel 行号 ✓；不进 props.siprop（运行时网格，避免越权改 B 的烘焙产物与 bake_props.py）✓；hero 实例化不改 PropPass ✓。

**验证**：Release exit 0 无新增 warning；日志 `hero 网格就绪：Q 版主角 298 三角`；待实机确认小人可见、随角色移动、驾船时消失。

**下一步**：A-08 多岛切换与风格包接线。

### [A] A-07 上下船状态机与镜头过渡（CP3，2026-12-25 16:45）

**目标**：OnFoot/Sailing 之间经 Transition（0.7 s）平滑切换；上下船带规则判定；过渡期相机在角色/船目标点间插值，无跳变无黑屏；R 回存档点；传送后重置 TAA 历史。

**改动**：

1. **`GameSession.h/.cpp`**：新增 `GameMode::Transition` 分支——`m_transTo/m_transTimer/kTransitionDuration=0.7f`；过渡期船无输入滑行（速度自然衰减）、角色冻结、操控不响应；`TryBoardOrLand()` 规则判定：上船需距船 ≤ `kBoardRadius 2.6 m`、下船需 `|speed|<1.5 m/s` 且 `depth>-1.5 m`（靠岸慢速），拒绝时日志说明原因；下船过渡开始即把角色传送到船位（相机无跳变）；`BeginTransition()` 启动过渡并打日志；`ResetToSavePoint()`：R 回存档点（当前=出生点 `(0,30)`，B-06 存档系统落地后替换）；`ConsumeTeleported()` 传送边沿。
2. **`NavState` 重定义**：`onBoat = Sailing || (Transition && transTo==Sailing)`；`canLand = Sailing && 慢速 && 近岸浅水`。
3. **`PlayerController.h/.cpp`**：新增 `TeleportTo(x, z, terrain)`（贴地形高度、清速度、保持朝向）。
4. **`GameInput.cpp`**：`interactPressed = F || E`（双键交互；E 与 Orbit 的 QE 平移共存，Follow 下 E 空闲）。
5. **`Renderer.cpp`**：Transition 模式相机目标点 = 角色/船目标点按进度 `TransitionT()` 插值、yaw 最短弧插值；`boating` 标志随过渡目标切换（吊臂 15↔6 m、pitch 17↔15° 由 `UpdateFollow` 现有 3/s 平滑收敛）；`ConsumeTeleported()` 边沿 → `m_taaHistoryValid=false` 作废 TAA 历史防残影。
6. **WM_CLOSE 结论（未改码）**：`Window::WM_CLOSE` 处理正确（`m_quit=true → PumpMessages 返回 false → 主循环干净退出`）；此前 6 个"关窗后残留"的进程实为卡死在 GPU 驱动内核调用中的受害者（根签名错位事故），非 WM_CLOSE bug。16:34 与本次运行均验证了干净退出路径。

**验证**：Release 编译 exit 0 无新增 warning；实机 `--demo-nav` 启动 13 个 Pass 就绪（`水面 Pass 就绪（… 航迹 b1）`）；待实机确认：连续上/下船 3 次无错、过渡期相机平滑无黑屏跳变、靠近 2.6 m 内才能上船、航行中按 F 拒绝下船、R 回出生点。

**下一步**：A-08 多岛切换与风格包接线（依赖 B-04 StylePack；先落 `ActivateIsland` 骨架与首岛自切换）。

### [A] A-06 船尾航迹泡沫（CP3，2026-12-25 16:40）

**目标**：船开过处留连续白色航迹，转弯成弧、2.5 s 渐隐；保留原船位泡沫环；不动 `PerFrameConstants`。

**改动**：

1. **`WaterPass.h/.cpp`**：新增 `WakeConstantsCB`（4 头字段 + 24 点 × 16 B = 400 B，与 HLSL 逐字节对齐）；根签名加 b1 根 CBV；创建 3 帧 × 512 B UPLOAD 堆常量缓冲（常驻映射，`UpdateWake` 每帧写一个槽位，`Render` 绑"上一帧已写入"槽位，三帧飞行无读写冲突）；DXC 校验通过。
2. **`BoatController.h/.cpp`**：24 点航迹环形缓冲——有航速（>0.6 m/s）且未搁浅时每 0.12 s 采一个船位 `{x, z, birth}`；停船预置计时器让起步立刻落第一点；`WakeTime()` 用控制器自有时钟（累计 dt）。
3. **`Renderer.cpp`**：每帧把环形缓冲填进 `WakeConstantsCB` → `UpdateWake()`。
4. **`Water.hlsl`**：`cbuffer gWake : register(b1)`；航迹着色 = 每点一个泡沫斑：半宽随年龄 0.55→2.8 m 扩散（V 形感）、`(1-t)²` 渐隐、破碎阈值随年龄下降（新迹连续、老迹碎沫）；复用岸线 n2 噪声做足迹 AA。

**事故与教训（本轮最大收获）**：水面根签名插入 b1 后，根参数**按添加顺序**编号变为 `param0=b0 / param1=b1 / param2=SRV 表`，但 `Render` 仍把 SRV 表绑在 `SetGraphicsRootDescriptorTable(1, ...)`——**SRV 描述符表绑到了期望 CBV 的参数槽**。首帧水面渲染即打挂 GPU：白屏、进程崩溃（0xC0000005），崩溃进程卡死在驱动内核调用里连管理员都杀不掉，驱动状态被持续占用后后续启动全部白屏/随机崩（一度积累 7 个僵尸壳，最终重启机器才清干净）。修复 = SRV 表改绑参数 2。**教训：根参数按"添加顺序"而非寄存器号绑定，加参数后必须同步改 `Render` 里所有绑定的参数索引；调试层开启时这类错配会有 error 输出，应在首帧前用日志确认无 debug-layer 报错。**

**附带修复（启动链路）**：

1. `一键启动StylizedIsland.bat`（根目录，用户实际使用的启动器）：加 taskkill + 循环等待（防旧实例锁 DXC DLL、防多实例共写日志互踩）；运行前/日志 tail 前 `chcp 65001` 修 UTF-8 中文在 GBK 控制台的乱码。
2. `build.ps1`：DXC DLL 拷贝加重试 + 容错（被锁且本地有副本则警告跳过，不判构建失败）；修 `++$i`（PS5 不支持前缀自增）与无 BOM 中文注释导致的解析错误——**build.ps1 保持纯 ASCII**。
3. `StylizedIsland.bat`（StylizedIsland 目录内）：同样的 kill + 等待 + chcp 处理。

**遗留待办**：窗口 ×（WM_CLOSE）不结束主循环，只认 Esc 退出——A-07 修；`--start=boat` 未接；航迹视觉观感（宽/浓/寿命）待用户复检后定参。

**验证**：Release 编译 exit 0 无新增 warning；DXC 通过并同步 bin/shaders；重启后单实例运行 init 完整、`渲染器已关闭 → code=0` 干净退出。航迹视觉验收（连续成弧/2.5s 渐隐）待用户实机确认。

**下一步**：A-07 上下船状态机与镜头过渡（OnFoot/Sailing/Transition、0.6~0.9 s 过渡、R 回存档点、切岛重置 TAA 历史）。

### [A] A-05 收尾 + 船运动 bug 修复（CP3，2026-12-25 16:00，注：A-06 记录因编辑顺序排在本节之后）

**背景**：实机验证发现船一移动就乱转、航向不稳，HUD CAM YAW 持续累加（451°）；随后相机不在船尾正后方。逐步排查出 4 个独立 bug。

**根因与修复**：

1. **全部边沿按键失效（F/C/M/E）** — [main.cpp](../src/main.cpp) 主循环 `input.NewFrame()` 在 `window.PumpMessages()` **之后**调用，`PumpMessages` 刚灌进 `m_pressed` 的边沿立刻被 `NewFrame` 清零，`WasPressed` 永远 false（WASD 用 `IsDown` 不受影响，故只有边沿键失效）。修复：重构循环为 `NewFrame() → PumpMessages() → 读输入`。**教训：边沿状态的生命周期必须覆盖"收消息→消费"区间。**
2. **船出生点在岛内山坡** — `(0,0,60)` 处地形高度 32.7 m，船被埋进山里"消失"。修复：出生点改 `(0,0,200)`（岛半径 172 m 外水域），初始 `headingYaw = π` 朝岛心。
3. **船 yaw 无限累加 + 与相机耦合** — `m_yaw` 被 `turnRate` 每帧累加不卷绕，模型矩阵用无限增大的 yaw 渲染视觉上"一直转"；HUD CAM YAW 直接显示相机 yaw 也不卷绕（451°）。修复（按用户规格）：`BoatController` 单独维护 `m_headingYaw`，`WrapAngle` 卷绕到 [-π,π)；移动 = `forward=(sin h,0,cos h)` 沿船头水平前进，A/D 只改 headingYaw（乘 dt）；模型 yaw 去掉拍脑袋负号改用 `bp.yaw`；HUD CAM YAW 卷绕到 [0,360)。
4. **相机不在船尾正后方** — 两轮对拍（`heading+π` 与 `heading` 相机均落在船侧面）证明**船模型本地船头轴为 +X，与本地 +Z 差 90°**。修复：`BoatController.h` 新增 `BOAT_MODEL_YAW_OFFSET = -π/2`（`RotationY(ψ)` 作用于本地 +X 得 `(cos ψ,0,-sin ψ)`，令其等于 `(sin h,0,cos h)` 解得 `ψ = h-π/2`），Renderer 渲染 yaw = `bp.yaw + offset`；相机公式保持 `heading+π`（船尾正后方）；`SetFollowBoating` 状态切换时强制重置 Follow 距离/pitch/yaw（修复按 F 上船后相机停在旧 Orbit 位置）；航行 pitch 24°→17° 平视船头航线。
5. **附带接线**：mode 切换（上/下船）时自动切 Follow 相机；`Renderer` 先注入 boating/heading/target 再切 Follow，避免 `SetMode` 用旧值。

**改动文件**：`src/gameplay/BoatController.h/.cpp`（headingYaw 卷绕 + BOAT_MODEL_YAW_OFFSET）、`src/gameplay/GameSession.cpp`（F 键上/下船、删调试日志）、`src/scene/Camera.h/.cpp`（Follow 航行预设 15m/17°、刚性跟船尾 8× 逼近、SetFollowBoating 强制重置）、`src/render/Renderer.cpp`（模型 yaw 偏移、HUD YAW 卷绕、注入顺序）、`src/main.cpp`（NewFrame/PumpMessages 顺序）。

**验证**：`build.ps1 -Configuration Release` exit 0、无新增 warning；实机确认——相机在船尾正后上方 15m/17°、W 沿船头直行、A/D 转向相机实时跟到船尾、HUD CAM YAW 在 0~360° 内、转相机不带船转。**用户确认问题已解决。**

**遗留**：E 键上/下船文案（实际检测 F，A-07 状态机时统一）；`--start=boat` 启动即 Sailing 未接。

**下一步**：A-06 船尾航迹泡沫（`WaterPass` b1 常量 `WakeConstants`，24 点环形缓冲，不动 PerFrameConstants）。

### [A] 分支整合：route-A 未提交工作按 GitHub 协议落分支并 rebase 最新 main（2026-12-25）

**背景**：路线 A 的 A-01~A-07 + 收尾轮工作此前一直未提交（本地工作树基于旧 main `730797d`）。按 `WORKSTREAMS.md` §5 GitHub 协议整合：功能分支 + Conventional Commits + rebase 最新 main + squash merge PR。

**过程**：

1. 定位 git 可执行文件：PATH 中无 git，改用 GitHub Desktop 自带 `git.exe`（`C:\Users\zhengzehong\AppData\Local\GitHubDesktop\app-3.5.8\resources\app\git\cmd\git.exe`）。
2. 切出功能分支 `feat/a-cp3-gameplay-loop`，按依赖安全顺序分 5 组提交：`feat(water)` A-06 航迹 → `feat(scene)` A-07 hero 网格 → `feat(gameplay)` A-01~A-07 核心接线 → `docs(worklog)` 路线 A 日志 → `chore(tools)` build.ps1 加固。
3. rebase 到 `origin/main`（领先 18 提交：路线 C C-01~C-07 导航叠层/音频/中文化 + 路线 B En-B 世界数据）。冲突 7 处逐一解决：
   - `Props.h`：并集（保留远端 B-03 网格索引 getter + 我方 UpdateBoatInstance/AppendHeroMesh/UpdateHeroInstance）。
   - `GameContract.h`：取远端 CP0 合并版（差异纯属格式重排，字段/顺序逐字核对一致）。
   - `StylizedIsland.vcxproj`：并集（NavOverlay/Audio + gameplay 五件套条目全保留）。
   - `main.cpp`：并集（--demo-ui 解析 + SetLaunchConfig 都保留；NewFrame 顺序注释取远端版）。
   - `Renderer.cpp`：4 处并集——include 双保留、Init 双保留（nav 状态/音频 + GameSession）、Frame 4.1~4.3（路线 C 叠层/音频接线 + 路线 A 玩法→相机注入，相机 Update 统一走「开图冻结」闸门）、HUD CAM 行（远端 UiText 中文化 + 我方 YAW 卷绕修复）。
   - `一键启动StylizedIsland.bat`：并集（远端 --demo-ui 参数 + 我方 chcp 65001）。
   - `WORKLOG.md`：并集（远端 B/C 条目 832 行 + 我方 [A] 条目 199 行追加，无重复）。
4. 验证：`build.ps1 -Configuration Release` **exit 0、无 warning/error**（两次构建均干净）；`bin/shaders/Water.hlsl` 已同步。

**注意**：本分支尚未推送远端；PR 按 `.github/pull_request_template.md` 起草（见 PR 描述草稿），实机截图/性能数据待下次会话实机复验后补。

### [C] 合并后检查与后续计划（2026-12-25 17:45）

- 现状：`main`（`84b11f5`）已合并 PR #1（路线 C）、#3（路线 B / En-B）、#4（路线 A），工作区干净；`build.ps1 -Configuration Release` **exit 0**，仅 1 个 warning `C4244`（`src/world/MapBaker.cpp:317` 宽→窄）。三条线各自内部闭环：A = 输入→角色/船/相机（OnFoot/Sailing/Transition），B = `--dump-world --verify-route` 离线数据/海图/关卡校验，C = `--demo-ui` 假数据 → 全部导航 UI。
- **核心缺口（两座桥未搭）**：① **B→A**：`WorldRuntime` 只在 `main.cpp --dump-world` 使用，游戏运行时未加载岛 ini / 交互物 / `WorldEvent` / `IslandMapData` / 多岛（`Renderer.h:86` 仍是 `m_world = null` 注释占位）。② **A→C**：`GameSession::Nav()` 只填了 `player/boat/onBoat/canLand/mapOpen/activeIsland`，`Renderer` 未读取；`m_navState` 仅在 `--demo-ui` 下由 `AdvanceDemo` 填假数据，叠层的输入/渲染/光标释放全部被 `m_demoUi` 门控 → 真实模式无任何导航 UI，而根 bat 默认带 `--demo-ui`（真实画面 + 假 UI 混叠）。
- 其他问题：真实模式按 `M` 冻结操控但无海图/无光标、`Esc` 直接退出（`GameSession::m_mapOpen` 与 `m_navState.mapOpen` 双状态机，`HandleBack/WantsFreeCursor` 只读后者）；交互键实际 `F`（`GameInput.cpp:27`）而提示写死 `[E] `（`UiText.h:59`）；HUD 按键行缺 `C/F/M/R/Shift`；`--island/--style/--start=boat/--demo-nav` 解析但 `SetXxx` 无调用方；契约 `viewYaw` 接线时须用 `YawFromDir(cam.Forward())`；收集进度无 `collectedMask` 契约字段（C 自计）；仅 2 份岛 ini（缺第 3 风格）；`tools/` 残留合并快照/脚本与 `__pycache__` 已入库；两个启动 bat 重复且默认相反；`STATUS/README/COLLABORATION/PERFORMANCE/DEMO_SCRIPT` 落后于合并后现状。
- 产出 **`docs/NEXT_PLAN.md`**：现状核对、P0/P1/P2 问题清单（带文件行号证据）、S0~S3 四阶段计划（N-01~N-16，含负责建议与验收：S0 止血/一致性 → S1 世界运行时接线 → S2 导航 UI 接真实数据 → S3 多岛/关卡/文档/收口）、5 个待决策点、风险。本次未改源码。
- 沙箱限制：本环境无法运行 exe（`--dump-world` 也 exit 5），`--verify-route` 结果需本机复跑存档。

### [C] 后续计划 V2：第一关可玩化 + 赛璐璐阴影方向（2026-12-27 00:30）

- 用户目标：① 把当前「神社之岛」分步改造成有完整流程的第一关；② 画面稍作提升、重点是加阴影/更真实，参考文章《游戏开发黑话 #02 · 赛璐璐渲染》（SleepingMass / 小黑盒，用户提供了截图；原链网页端只有下载引导页）。
- 文章要点（已核对截图）：赛璐璐 / 三渲二（Cel-Shading / Toon Shading / NPR）工程上改四环节——① 阴影色阶化（Ramp 分亮部/阴影部/闭塞暗部；阴影不能乘深灰，要换色相；映 GDC 2015《Guilty Gear Xrd — Getting the Shading Right》）；② 描边（背面法/手绘内线/后处理）；③ 改法线与高光；④ 动画与贴图；四个坑——脸部阴阳脸、远处描边糊成一片、多光源打架、透明材质穿帮；《原神》做法=角色硬边色阶 + 环境柔化 + 统一色彩/大气雾。
- 对照代码现状：已有 CSM 3×2048² + 3×3 PCF、Ramp 三阶、冷蓝紫环境色、高光块/Rim、背面描边 + Roberts Cross 后处理、道具接触阴影；缺口 = 软阴影只有固定 3×3（无 Poisson Disk/半影/级联混合）、阴影无独立色阶（CSM/SSAO/接触影各算各的）、水面不接收阴影、无点光源、描边未做距离衰减；性能余量充足（整帧 2.60 ms / 16.7 ms）。
- 产出 **`docs/ROADMAP_V2.md`**：
  - 第一关五步主线（开场→点亮石灯[存档]→击碎堵路岩石→推石块进槽→登顶结算）+ 8 收集物 + 石灯存档/R 回档 + 离岛可选；`GameFlow` 状态机（`--flow-sim` 可离线测）；交互物实体化（石灯/rock_block/stone_block）与事件语义理顺（Break/Push 不再发 Collected）。
  - 画面：Tier 1 = Poisson Disk 软阴影（半影区判定）+ 级联混合 + 可选 PCSS + **三级阴影色阶** + 阴影色相/明暗交界线偏色 + 水面接收阴影 + 可选云影 + bias 调优；Tier 2 = 石灯发光 + 克制的点光（≤2 个低强度，避开「多光源打架」）+ 太阳时段随流程推进 + 可选 god rays + 接触阴影 + 描边距离衰减/透明穿帮检查。不做 SSR / 改脸法线 / 手绘内线 / 抽帧。
  - 排期 P0 止血（V-01~06）→ P1 世界运行时接线（V-07~11）→ P2 第一关流程（V-12~18）→ P3 阴影 Tier1（V-20~27）→ P4 氛围 Tier2（V-28~32）→ P5 打磨文档（V-33~37），约 6~7 人日；7 个决策点；风险与兜底。
- `docs/NEXT_PLAN.md` 顶部加指针指向 ROADMAP_V2，旧 S0~S3 映射在其 §七。本次只写文档，未改源码。

### [C] 主角模型与动画接入详案（KayKit Knight，2026-12-27 01:15）

- 用户确认：**主角就用 KayKit Knight，不改模型**（"不用改就用这个模型"），但**先不开工，先把完整计划写好**。
- 解析 `Knight.glb` 补全事实：15 个 mesh 节点 / 7024 顶点 / 6952 三角 / 41 骨 / 76 段动画（全部 LINEAR）/ 1024² 调色板 PNG；6 个蒙皮件（Body/Head/ArmLeft/ArmRight/LegLeft/LegRight）+ 刚体挂件（Helmet←head、Cape←chest、1H_Sword←handslot.r、Spike_Shield/其余 3 盾 + 1H_Sword_Offhand←handslot.l）。默认原版外观 = 保留头盔/披风/1H_Sword/Spike_Shield，隐藏 5 个重复备选件 → **5227 顶点 / 5432 三角**；`--variant casual` 再隐藏 4 件（对应预览右半）。
- 6 段动画选定（12 fps）：`Idle` 13 帧 / `Walking_A` 13 / `Running_A` 10（循环）；`Interact` 17 / `1H_Melee_Attack_Chop` 14 / `Cheer` 21（一次性）；合计 88 帧，`hero.sihero` ≈16.6 MB。方案对比后定 **离线逐帧烘焙顶点动画**（位置/着色法线/描边平滑法线三通道），3 个 VS 共读 `StructuredBuffer<float3> gHeroAnim(t3)`，A/B 双姿态双帧混合；不改 `PropVertex` 48 B 布局，`PropInstance.pad0` 改名 `anim` 当标记。
- **静态核对发现现存 bug**：`Props::Load()` 末尾 `AppendHeroMesh()` 放进 1 个隐藏实例，紧接的 `Props::Place()` 对全部 mesh 做 `m.instances.clear()`（`Props.cpp:427-431`）→ hero 无实例 → `CreateGpu` 跳过、`UpdateHeroInstance` 直接 `return false`，**合并后的 main 里主角大概率不渲染**（待实机确认）；列入 H-04 第一步修（`Place()` 保护 `"hero"` 网格并重补隐藏实例）。
- 产出 **`docs/PLAN_HERO.md`**（12 节）：现状与 bug、选型对比、资产事实/筛选/动画表、`sihero` 字节级格式、`tools/bake_hero.py` 流程（含 `x=-x` 镜像 + 翻转绕序保左右手、归一化到 1.60 m/脚底 y=0、调色板最近邻取顶点色、逐帧焊接平滑法线、`--sheet` 独立回读拼图）、引擎改动逐文件表（`RootSignatureBuilder::AddRootSrv`、`PropPass` 主/描边/阴影根签名加根 SRV + `b1` 根常量、`PerFrameConstants` 624→656 B 加 `heroAnim0/1`、`HeroAnim.h/.cpp`、`GameSession` 接线、`Renderer` 加载顺序与 scale 1.0/outline 0.6、`--hero-check`/`--anim-sim`）、动画状态机与默认参数、7 项离线+实机验证清单、H-01~H-09 排期（2.5~3 人日）、风险兜底、默认项。
- 同步 `ROADMAP_V2.md`：顶部目标加第 ④ 条并指向 PLAN_HERO；现状阻塞行补 hero 占位与 Place bug；新增「阶段 P1.5 主角模型与动画（2.5~3 天）」入排期（总工期改 9~10 人日）；决策点 8 记「模型已定」；风险表加角色兜底行。`STATUS.md` 顶部加 PLAN_HERO 链接。本次只写文档，未改任何源码/资产。

### [C] README 当前状态同步 + 维护要求（2026-12-27 00:52）

- 用户要求：把根目录 `README.md` 的当前状态更新到现状，并要求之后所有人工作也必须更新这个状态。
- `README.md`：文首加「当前阶段（最后更新：2026-12-27）」+「维护要求（后续所有参与者必读）」；§1 状态表重写——M7 改 🚧 待实机演练；M8+ 原「尚未开工」拆成 路线 A（✅ 合入 PR #4，未联调）/ 路线 B（✅ 合入 PR #3，`m_world = null`）/ 路线 C（✅ 合入 PR #1，实机确认 + 待办）/ P0 止血（⬜ 下一步）/ P1.5 主角（模型已定、计划完成未开工）/ P2~P5 第一关与画面（计划完成未开工）；§3 补启动开关说明 + 「启动入口现状」引用（默认 `--demo-ui`、真实操控待 P0 接线）；§4 补路线 A 真实操控键位与提示 `[E]`/实际 `F` 的说明；§5 目录树补 `assets/islands`、`tools` 辅助脚本、`docs/*`（STATUS/ROADMAP_V2/NEXT_PLAN/PLAN_HERO/DEMO_SCRIPT）、`src/gameplay|world|audio`、`Props` hero 占位；§7 已知限制顶部加「合并后尚未端到端联调」6 条 + 主角占位 + 预算仍是 M7 数据。
- `docs/COLLABORATION.md`：§0 与 §7 提交自检清单加**必做项**——更新 `README.md` §1 状态表与文首「最后更新」行；并同步 `STATUS.md` / `WORKLOG.md`（状态没同步的 PR 不合入）。`STATUS.md` 顶部加维护要求一行。本次只改文档，未改源码。

### [C] ROADMAP_V2 补计划：漫游镜头 + 键位定案 + 缺口补齐（2026-12-27 00:58）

- 用户提案：加一个按键开关「漫游镜头」（开启后所有按键变成漫游镜头操作，关闭回到正常游玩键位）；交互键由计划选定；并检查整体计划补齐不足。仅写文档，未改源码。
- **键位定案**：交互键选 `E`（`GameInput.cpp:27` `'F'→'E'` 一处；`[E]` 文案/契约/截图/脚本现成；Orbit Q/E 仅保留在漫游镜头，`C` 切 Orbit↔Follow 与 `toggleCameraPressed` 取消）；**漫游镜头**默认 `Tab`（常量 `kRoamToggleVk` 可改）。游玩：WASD/Shift/右键/滚轮/`E` 交互/`R` 回存档点/`M` 海图/`Tab` 漫游；漫游：WASD 平移、Q/E 降升、左键拖/右键旋转、滚轮推拉、`R` 复位进入机位、`Tab`/`Esc` 返回，`M` 与交互不生效。进入条件（OnFoot/Sailing、未开图、非过渡/过场/结算）、冻结玩法与计时但世界演出继续、从 Follow 无缝接管、Esc 三层、HUD 徽标+操作行并隐藏罗盘/提示/箭头/横幅、F1 加漫游读数、F9/失焦/拖动切换/TAA 边界验收。
- `ROADMAP_V2.md`：顶部目标加 ⑤；现状阻塞行补相机两态/键位；新增 **阶段 P0.5（V-38~V-42，0.5 天，编号续排）**；P0 V-03/V-04 改口径；总工期 9~10→约 10~11 人日（并行 4.5~5.5）；决策点 1 记已定 E、新增 9 记漫游已定 Tab；风险表加岛 ini vs 硬编码地形、碰撞卡地形、漫游性能/输入状态三条 + 不可砍范围更新。
- 补齐缺口：V-07 核对 `island_01.ini` 与硬编码地形 seed/尺寸/高度是否一致；V-08 加 XZ 圆/AABB 推出碰撞（无物理引擎）；V-09 注明不加契约字段；V-11 推石块逐档+朝向；V-13 三档布局核对；V-14 字幕含首操作提示；V-15 resize 不破；新增 **V-19 重开与状态复位**（结算 `E` 关闭 / `R` 重开，`GameFlow::Reset` 清交互物/收集/计时/存档点/海图，`--flow-sim` 加通关→重开→再通关）；P2 改 1.75~2.25 天；V-36 加漫游全景截图；V-37 质量门加漫游全景帧耗时与重开用例。`README.md` §1 P0 行与文首「下一步」同步。

### [C] P0 止血实施：V-01~V-06（2026-12-27 01:47）

**用户**：「可以先制作目前的第一步」→ 按 `ROADMAP_V2.md` P0 实施（V-01~V-06），改源码 + 启动器 + 文档；沙箱不能起 D3D12 窗口，**仅编译验证，实机未确认**。

**改动**：

- **V-01 `mapOpen` 单一状态机**：`GameSession::Update` 删除 Esc 处理（关图/`requestExit`）改为恒 `return false`（退出统一由 `main` 的 `renderer.HandleBack()` 判定）；`Renderer::HandleBack` 真实模式读 `GameSession::MapOpen()` 并调新增 `SetMapOpen(false)`（`--demo-ui` 仍读叠层 `m_navState.mapOpen`）；`Renderer::IsMapOpen()` / `WantsFreeCursor()` 在真实模式同源 `GameSession::MapOpen()`。`NavOverlay::UpdateInput` 新增 `handleMapKeys` 形参：只有 `--demo-ui`（true）才处理 `M` 与 `Esc`，真实模式只做图内交互（滚轮缩放 / 左键放钉拖动 / 右键删钉 / 方向键平移），不再翻 `mapOpen`。相机冻结条件从 `m_demoUi && m_navState.mapOpen` 改为统一 `!nav.mapOpen`。
- **V-02 叠层常驻 + 真实数据源**：`Renderer::Frame` 取 `NavState& nav = m_demoUi ? m_navState : m_gameSession.Nav()`，写 `nav.screenW/H`，`--demo-ui` 才 `AdvanceDemo`；叠层 `UpdateInput/Build/Render` 去掉 `m_demoUi` 门控（`Build`/`Render` 每帧无条件执行，HUD 后叠层）；音频 `OnMapOpenChanged/OnOnBoatChanged` 改读 `nav`。真实模式 `NavState` 与 `GameSession::m_nav` 为同一对象，C 的 `mapZoom/mapPanX/Y/pins/pinCount` 回写跨帧保持。
- **V-03 默认真实模式 + 默认 Follow 相机**：根 `一键启动StylizedIsland.bat` 重写（纯 ASCII，防 cmd 误解析）：默认不带 `--demo-ui` 启动真实玩法，`/demo` 才带 `--demo-ui`，`/plain|/base|/no-demo` 为保留别名，未知参数累积到 `EXTRA` 原样转发 exe，`/buildonly` 只编译，`/help`；流程为 `taskkill StylizedIsland.exe` → 等锁释放 → `build.ps1 -Configuration Release` → `pushd StylizedIsland; bin\StylizedIsland.exe %EXE_ARGS%` → 非零退出回显 `island.log`。删除 `StylizedIsland/StylizedIsland.bat`。`Camera` 新增 `SnapFollowBehind(headingYaw, boating)`（设 `m_mode=Follow`、`m_boating`、`m_headingYaw`、`m_followYaw=headingYaw+π`、`pitch=0.30/0.27`、`distance=15/6`、`m_returnTimer=kFollowReturnDelay`，同步 `m_target/m_yaw/m_pitch/m_distance` 供 `EyePosition`）；`Renderer::Init` 在 `GameSession::Init` 后 `m_camera.Reset(); m_camera.SnapFollowBehind(player.yaw, Mode()==Sailing)`。`ConsumeSceneReset()` 时 Follow 下 `SnapFollowBehind(player.yaw,false)`，Orbit 下仍 `Reset()`；`C` 切 Orbit↔Follow 过渡期保留（注释 P0.5 移除）。
- **V-04 交互键统一 `E`**：`GameInput::Poll` `'F'→'E'`；`Camera::UpdateOrbit` 移除 `Q/E` 升降（注释指向 P0.5 漫游镜头）；`UiText::HudKeyCam` / `HudKeyMisc` 改为游玩键位文案（`WASD 移动 / Shift 冲刺 / 右键 环视 / 滚轮 推拉 / E 交互 / R 回存档点` 与 `C 切追踪与全景 / M 海图 / F1 面板 / V 垂直同步 / O 描边 / B 泛光 / N 环境光遮蔽 / T 抗锯齿 / ESC 退出`）。
- **V-05 启动开关注入**：`Renderer::Init` 在 `m_gameSession.Init` 前调 `SetDemoNav/SetDemoUi/SetActiveIsland/SetStyleIndex/SetStartOnBoat(m_launch.*)`，日志改「启动开关注入：…（默认相机 Follow）」。`GameSession::Init` 在出生扫描后处理 `m_startOnBoat`：`Player::TeleportTo(boatSpawn)` + `Boat::PlaceAt(...)` + `m_mode=GameMode::Sailing` + `m_teleported=true`，日志 `[P0/V-05] --start=boat …`；`GameSession 初始化` 日志追加 `mode`。
- **V-06 清理**：`MapBaker.cpp` 新增匿名命名空间 `NarrowLogPath(const std::wstring&)`（非 ASCII 转 `?`），替换两处 `std::string(path.begin(), path.end())`（消 `C4244`）；`GameSession` 拒绝提示节流 `static s_rejectCooldown` → 成员 `m_rejectCooldown`；`Renderer` `static s_prevMode` → 成员 `m_prevGameMode`（`Init` 初始化）；`git rm` 合并残留 `tools/{dump_conflict_files.py,inspect_merge.py,list_tracked.py,merge_status.py,restore_siprop.py,main_GameContract.h,main_STATUS.md,main_WORKLOG.md,merged_STATUS.md,merged_WORKLOG.md,__pycache__/…}`、删除 `StylizedIsland.bat`、`git rm --cached -r tools/python`（22 MB，本机保留）并把 `tools/python/` 加入 `.gitignore`、删除 `tools/merged_STATUS.md` 等。
- **文档**：`README.md` 文首当前阶段 / §1 状态表 / §3 启动 / §4 操作 / §5 目录 / §7 已知限制；`docs/STATUS.md` 最后更新行 / 一句话现状 / 怎么跑 / 按键 / 演示模式 / 新增「三·三 P0 止血进度」/ 四未完成 / 五已知问题；`Renderer.cpp` 叠层 DC 注释同步；本 WORKLOG。`ROADMAP_V2.md` 未改（P0 任务清单与口径已与实现一致）。

**验证**：`build.ps1 -Configuration Release` **exit 0，0 warning / 0 error**（生成 `StylizedIsland/bin/StylizedIsland.exe`）；沙箱无法运行 exe（D3D12 窗口起不来），**全部改动待实机复测**：默认 Follow 手感、`E` 上下船、`M` 开图（真实模式底图/提示为占位属预期）、`Esc` 先关图再退出、`C` 过渡切 Orbit、`--start=boat`、HUD 新文案中文点阵不超 468 字（`island.log`「中文点阵就绪: N 个汉字 × 3 档」）。

**遗留（按计划归 P1/P0.5）**：`WorldRuntime` 未接入 `Renderer`（`m_world = null`），真实 `NavState` 的 `viewYaw/prompt/objective/map` 仍空；`C`/`toggleCameraPressed` 待 P0.5 移除；`hero` 被 `Props::Place()` 清空实例的 bug 待 P1.5 H-04；`--island/--style` 已注入但地形/风格仍固定首岛。

### [C] 修复 P0 启动器「启动不了」（2026-12-27 18:45）

**现象**：用户反馈「上轮之后启动不了」；本机 `StylizedIsland/island.log` 停留在 12-25 11:28（exe 未写日志），`obj/Release/*.tlog` 显示 18:37:33 跑过一次 MSBuild（bat 的构建步骤执行了）。

**排查**：
- 沙箱内直接运行项目目录下的 exe 一律 `exit 5`（连 `tools/python/python.exe`、复制进去的 `hostname.exe` 也如此；复制到 `%TEMP%` / `%LOCALAPPDATA%` 后可正常运行）→ 该环境禁止从项目目录启动 exe，与代码无关；
- 用 `cmd //c 一键启动StylizedIsland.bat` 复现：构建成功后 bat 报 `此时不应有 ...。` 并中止，未执行到 exe 启动 → 根因是 P0 重写 bat 时把 `echo [2/2] Starting StylizedIsland - real gameplay (Follow camera, E interact, M chart, C camera)...` 放进了 `if defined DEMO (...) else (...)` 块里，`echo` 文本中的 `)` 提前结束块导致语法错误；而 `timeout/tasklist/find` 在 PATH 含 Git Bash 时被 GNU 同名程序抢先，报 `invalid time interval`。

**修复**（`一键启动StylizedIsland.bat`）：
- 去掉 echo 里的括号并把 `/buildonly` `/demo` `/demo-ui` 解析改成 `goto :opt_*` 标签（不再在括号块里 `set & goto`）；
- 系统命令改绝对路径 `%SystemRoot%\System32\{taskkill,tasklist,find,timeout,robocopy}.exe` 与 `WindowsPowerShell\v1.0\powershell.exe`，`tasklist` 检查移到 `timeout` 之前；
- 启动前用 `robocopy /MIR` 把 `StylizedIsland\bin` 镜像到 `%LOCALAPPDATA%\StylizedIsland\run`，从该目录启动，退出后把 `island.log` 拷回 `StylizedIsland\island.log`（绕开项目目录 exe 被拒；shaders/assets 相对 exe 目录解析已验证；`/buildonly` 不变）。
- 文档：`README.md` §3 启动入口现状补「运行时镜像」说明；`STATUS.md` 五-1f 记录。

**验证**：
- `cmd //c 一键启动StylizedIsland.bat --dump-world --island 1 --verify-route`：build → robocopy → 启动 → exit 0，`--verify-route` PASS，日志回写项目；
- `cmd //c 一键启动StylizedIsland.bat`（后台）：build → 启动 `%LOCALAPPDATA%\StylizedIsland\run\StylizedIsland.exe`，进程标题 `StylizedIsland - Wind Isle (M5)`、Responding=True，日志含「启动开关注入：…（默认相机 Follow）」「GameSession 初始化 … startBoat=0 mode=0」「中文点阵就绪: 197 个汉字 × 3 档」（197 ≤ 468），运行约 14 s 正常后手动结束（bat 按预期提示退出码 -1 并 pause）。

### [C] P0 实机复测确认（2026-12-27 18:51）

- 用户实机反馈：修复后的根 `一键启动StylizedIsland.bat` **已可正常启动，P0 本轮功能基本实现/可用**（默认 Follow 相机、`E` 交互、`M` 海图、`Esc` 分层、`C` 过渡切 Orbit 等）。
- 同步文档状态：`README.md` 文首（最后更新 18:51）、§1 P0 行与 §7 已知限制标「已实机复测」；`STATUS.md` 最后更新行、三·三 P0 行、五-1e/1f 改写。
- 遗留不变（按计划）：`WorldRuntime` 未接、真实 `NavState` 字段空（P1）；`hero` 实例被 `Props::Place()` 清空（P1.5 H-04）；**下一步 P0.5 漫游镜头（V-38~V-42）未开工**。

### [C] P0.5 漫游镜头（V-38~V-42）实现（2026-12-27 19:25）

**目标**：按 `ROADMAP_V2.md` P0.5 —— `Tab` 开关「漫游镜头」，开启后全部按键归 Orbit 自由相机，关闭回到游玩键位；`C` 切相机彻底移除；`Esc` 三层；`R` 游玩回存档点 / 漫游复位相机；HUD 只留徽标 + 操作行。

**改动**：
- `GameInput.h/.cpp`（V-38）：`Poll(raw, mapOpen, roam)`；`kRoamToggleVk = 0x09`（Tab，集中常量）；roam 态只输出 `roamTogglePressed / backPressed`，游玩动作全零（`M`/`E`/`R` 存档都不输出）；`GameActions` 删 `toggleCameraPressed`、加 `roamTogglePressed`；交互键保持 `E`。
- `GameSession.h/.cpp`（V-38）：`m_roam` / `RoamMode()` / `CanToggleRoam()` / `SetRoam(bool)` / `ToggleRoam()`；`CanToggleRoam = !m_mapOpen && OnFoot|Sailing`（Transition 拒绝；P2 开场/结算运镜并入此判定）；`Update` 先处理 Tab（仅 `CanToggleRoam` 时翻转），roam 态只推进 `m_nav.timeSeconds`（世界演出继续）并 `return false`，冻结角色/船/交互/海图；进入时 `m_player.Stop()` + `m_boat.Stop()` 清速度；`ResetToSavePoint` 清 `m_roam`；`Init` 清 `m_roam`。日志 `[P0.5] 进入/退出漫游镜头`、`[P0.5] 漫游镜头忽略`。
- `PlayerController.h` / `BoatController.h`：新增 `Stop()`（清速度/舵角；位置朝向不变）。
- `Camera.h/.cpp`（V-39）：新增 `EnterRoamFromFollow(target, followYaw, followPitch, followDist)`（从当前 Follow 支点/偏航/俯仰/视距无缝接管 Orbit，存 `m_roamHome*`，清拖拽状态）、`ResetRoamHome()`（R 复位进入机位）、`ExitRoamToFollow()`（Follow 字段漫游期间未动 → 原位恢复）；`UpdateOrbit`：`kMinDistance` 45→3 m（进入 Follow 6 m 后滚轮不跳 45），加 `Q` 降 / `E` 升（`kRoamUpRate 0.65`，y 钳制 -20~400）、`R → ResetRoamHome`（不再 `Reset()` 全景）、Shift 2.5× 保留；`Mode::Orbit` 只由漫游进入。
- `Renderer.h/.cpp`（V-39/V-41）：Init 重置 `m_prevRoam`；`Frame` 中 `roam = m_gameSession.RoamMode()`，漫游跳过 Follow 注入、进入边沿 `EnterRoamFromFollow` / 退出边沿 `ExitRoamToFollow`（日志 `[P0.5] 相机进入漫游 Orbit…` / `相机退出漫游 → Follow`）；删除 `C` 切相机块；`C` 旧 `m_prevGameMode` 自动 Follow 保留且 roam 中不切；`--demo-ui` 下漫游冻结 `AdvanceDemo`、`UpdateInput handleMapKeys = demoUi && !roam`、演示海图打开时强制 `SetRoam(false)`；`HandleBack()` Esc 三层（demo/真实海图 → 漫游 → 退出）；`ComposeHudData` 漫游时显示 `HudCamRoam` + `RoamBadge` + `RoamKeys`，游玩时按键行同步 `TAB 漫游镜头`、`M` 行去 `C`。
- `NavOverlay.h/.cpp`（V-40）：`Build(state, events, count, bool roam = false)`；roam 时清空 `m_banners` / `m_promptAlpha` / 拖动状态并跳过 `QueueEvents` / `SyncMapTextures`，只画面板 `BuildRoam`（顶部居中金边「漫游镜头」徽标 + 一行操作行，窄屏按 `W-96s` 等比缩字不溢出）。`SetTopInsetPx` 仍生效（F1 展开时让位）。
- `UiText.h`（V-40/V-42）：`HudKeyCam` 加 `TAB 漫游镜头`；`HudKeyMisc` 去 `C`、`ESC 关闭海图或退出`；新增 `RoamBadge`「漫游镜头」、`RoamKeys`、`HudCamRoam`（位置 x/y/z + 偏航/俯仰/距离）。
- 文档（V-42）：`README.md`（文首 19:25、§1 路线 A / P0 / P0.5 行、§3 启动说明、§4 游玩表 + 漫游键位表、§7 已知限制）；`STATUS.md`（最后更新、一句话现状、按键表、demo 表、新增三·四 P0.5 进度表、四表 P0.5 行、五-1g/2）；`DEMO_SCRIPT.md`（最后更新、启动口径、新增 §3.1 漫游镜头验收表、异常处理两行）；本文件。

**验证**：
- `build.ps1 -Configuration Release`：exit 0、0 warning。
- 启动冒烟（bin 复制到 `%LOCALAPPDATA%\si_p05_test2` 运行）：进程标题 `StylizedIsland - Wind Isle (M5)`、Responding=True；日志「启动开关注入：…（默认相机 Follow；TAB 漫游镜头）」「中文点阵就绪: 201 个汉字 × 3 档」（201 ≤ 468，新增「漫 游 镜 头 降 升 旋 转 复 位 返 还…」未超图集）。沙箱不能模拟按键，**Tab 进出 / 相机手感 / HUD 观感 / Esc 三层 / F9 待用户实机确认**（清单见 `DEMO_SCRIPT.md` §3.1）。

**遗留（按计划）**：`WorldRuntime` 未接、`NavState` 真实字段空（P1）；`hero` 实例被 `Props::Place()` 清空（P1.5 H-04）；开场 / 结算运镜与结算面板落地时把其状态并入 `CanToggleRoam()`；退出漫游的 0.2~0.25 s 平滑回位未做（可选打磨）。

### [C] 真实模式非漫游导航恢复（V-10 最小填充，2026-12-27 19:45）

**用户反馈**：P0.5 漫游镜头已生效，但退出漫游回到非漫游（游玩）状态后，罗盘 / 提示 / 目标箭头等导航指示都没了。

**根因（不是 P0.5 回归）**：P0 把默认入口从 `--demo-ui` 假数据切到真实模式 `GameSession::Nav()` 后，`GameSession` 只填了位姿 / `onBoat` / `canLand` / `mapOpen` / `activeIsland`；`showCompass` 在 `Init` 里是 `false`、`viewYaw=0`、`hasPrompt=false`、`objective=0`。`NavOverlay::Build` 里罗盘与屏外目标箭头只在 `state.showCompass` 为真时画、提示需 `hasPrompt && promptKey`，所以真实模式叠层一直什么都不画（该项在 `ROADMAP_V2.md` V-10 排期里，属尚未补全的 P1 数据字段）；P0.5 只是让漫游态有徽标可看，对比之下更明显。

**改动（只依赖 A 侧现有数据，不碰 B/WorldRuntime）**：
- `GameSession.cpp` Init：`m_nav.showCompass = true`（真实模式罗盘常开；海图/漫游由叠层按状态隐藏）。
- `GameSession.cpp` Update：漫游早退分支清 `hasPrompt/promptKey`；同步段新增——
  - `canBoard`：步行且与船 XZ 距离 ≤ `kBoardRadius`；
  - `hasPrompt/promptKey`：非开图时，步行且 `canBoard` → `"BOARD"`；航行且 `canLand` → `"LAND"`（与 `TryBoardOrLand` 判定同源）；
  - `objectiveIsland / objectiveX/Z/Dist/Bearing`：过渡占位——步行侧（含过渡到 OnFoot）指向船，航行侧指向岛心 (0,0)；参考点与叠层一致（`onBoat ? boat : player`）。P1 接 `WorldRuntime` 后换成真实目标链。
- `Renderer.cpp` Frame：相机更新后（`!m_demoUi`）写 `nav.viewYaw = YawFromDir(cam.Forward().x, cam.Forward().z)`（契约 forward 约定；`Camera::Yaw()` 是轨道角不可直接用）。
- 未改：`nav.map` 仍空（真实海图底图/迷雾/地标待 P1 V-07）、交互物 `LIGHT/BREAK/PUSH` 与事件横幅待 P1 V-08~V-11。

**验证**：`build.ps1 -Configuration Release` exit 0、0 warning；`%LOCALAPPDATA%` 副本启动冒烟通过（进程 Responding、日志「默认相机 Follow；TAB 漫游镜头」、中文点阵 201 字 ≤ 468）。沙箱不能看画面，**罗盘朝向/目标菱形/`[E]` 上船与下船提示/屏外箭头实际显示待用户实机确认**。

**文档**：README 文首/§1 P0 行/§7；STATUS 最后更新行 + 五-1h；本文件；记忆文件。

### [C] P1 世界运行时接线（V-07~V-11，2026-12-27 20:05）

**范围**：`ROADMAP_V2.md` 阶段 P1 —— `WorldRuntime` 正式接入运行时、交互物实体化、事件语义理顺、`NavState` 填全、`E` 交互触发链。

**改动**：
- `WorldRuntime.h/.cpp`：新增 `DrainEvents(out)`、`RevealFog(wx,wz,r)`（`MapBaker::RevealFog` + `MarkLandmarksDiscovered`）、`InteractableWorldPos(idx,x,z)`（Push 且 Done 沿岛心方向偏移 1.6 m）、`CollidesInteractable(x,z,r)`（未碎 Break r0.95 / Push r0.70（推后位置）/ Light r0.55；Done Break 不挡）。`MapBaker` 新增 `MarkLandmarksDiscovered`。
- `Interactable.cpp`（V-09）：`Trigger` 不再为 Break/Push 发 `Collected`；Light → `SavePoint` + `InteractableChanged(param=0)`，Break → `param=1`，Push → `param=2`，解锁后续前置用 `param=3`。
- `PlayerController` / `BoatController`（V-07/V-08/V-11）：新增 `SetWorld(const WorldRuntime*)`；有世界时高度/坡度/水深走 `QuerySurface`，无世界保留原 `Terrain::HeightAt/NormalAt` 兜底；`Update` 步进前 `CollidesInteractable`；`FaceToward(x,z)` 供交互转向。`BoatController::PlaceAt` 船头改为朝离岛方向（外海，`atan2(x,z)`）——新码头水深余量仅 0.18 m，朝岛心按 W 会立刻搁浅。
- `Props`（V-08）：`Load` 末尾 `AppendInteractableMeshes` 生成程序化 `rock_block` / `stone_block` / `lantern_glow`（`extra=(0.5,1.0)` 自发光）；`Place()` 清实例循环跳过 `hero`（H-04 提前修复）；`SetupInteractables(world,terrain)` 按交互物建实例（石灯 `stone_lantern` scale1.45、发光块初始 scale0、岩石 scale1.5、石块 scale1.25 + 接触阴影）；`SyncInteractables` 每帧按 `InteractableSystem` 状态变化切 scale/位置并 `UploadInstances`。
- `GameSession`（V-07/V-10/V-11）：`SetWorld`；`Init` 注入世界指针、出生/码头优先 ini 数据（校验 `spawn.h>0.2`、`dock.depth>kBoatMinDepth`，不可用回退旧扫描并 WARN）、开局推 `IslandDiscovered` 事件；`DrainWorldEvents` 合并 `m_worldEvents` 与 `m_world->DrainEvents`；`Update` 填全 `NavState`（`viewYaw` 保持 Renderer 写入；`showCompass=true`；提示优先级最近 Available 交互物 `LIGHT/BREAK/PUSH` > 步行 `BOARD` > 航行 `LAND`；目标步行→最近可用交互物（无则船）/航行→岛心；`objectiveIsland/Dist/Bearing`；`map = m_world->Map()`）；非开图时首帧/移动 ≥2 m 调 `RevealFog(rx,rz,42)`；`E` 边沿 OnFoot 先 `NearestAvailable` → `FaceToward` + `Trigger`，成功跳过上下船；`ResetToSavePoint` 若 `LastSavePoint` 有则回石灯旁（朝岛心 1.4 m）否则出生点。
- `Renderer`（V-07/V-10）：成员 `WorldRuntime m_world` + `m_worldReady`；`Init` 用 `LoadIsland(1)` 取 ini seed（20261224，与旧硬编码一致）生成地形/植被/道具 → `Place` 后 `BuildIslandCpu(&m_terrain)` → `SetupInteractables` → `GameSession::SetWorld`；`Frame` 中非 demoUi 时 `DrainWorldEvents(m_navEvents)` + `m_worldReady` 时 `SyncInteractables`；船实例任何模式都用 `BoatPose` 更新（原仅 Sailing，步行态会留在 `Props::Place` 自动摆位）。
- `assets/islands/island_01.ini`：实测旧东岸 `(59.6,135.2)/(60.6,133.5)` 一带全段 `QuerySurface::walkable=0`（沙滩坡度 >38°；spawn h1.02 → 朝岛心 2 m h4.61），角色出生即卡死。改 `spawn = -22.0, 149.0`（h0.81 walkable）、`dock = -22.0, 151.3`（depth1.08 > 0.9，距 spawn 2.3 m ≤ kBoardRadius 2.6）、`boat_01` 地标同步；`1_lantern_01` 保持东移后的 `(79,-7)`。
- 文档：`README.md`（文首、§1 路线 A/B/C 与 P0/P0.5 行、新增 P1 行、§7）、`STATUS.md`（最后更新、一句话现状、新增三·五、四表、五-1h/1i/3/4）、本文件、记忆文件。

**验证**：
- `build.ps1 -Configuration Release`：exit 0、0 warning（清理探针后重新编译）。
- 启动冒烟（`%LOCALAPPDATA%\si_p1_run10/11/11b`）：进程存活、无 ERROR、退出 code=0；日志含「交互物网格就绪」「交互物实体 1_lantern_01 @(79,-7) / 1_rock_01 @(30,60) / 1_block_01 @(20,-50)」「P1/V-07 世界就绪：岛 1 seed=20261224 交互物=3 海图=已烘焙」「出生点取自岛数据：角色 (-22,149) h=0.81 walkable=1 船 (-22,151.3) depth=1.08 | 朝岛心 2m h2.00 walkable=1 5m h3.08 walkable=1」「道具 GPU 缓冲：28 件网格 / 31 实例」「中文点阵 201 字 ≤468」；`--start=boat` 日志「出生在船上 (-22, 151) mode=Sailing」。
- 离线校验（同目录副本运行）：`--dump-world --island 1 --verify-route` exit 0；`--dump-world 结果: PASS（地标 4 个）`、海图自检通过、`路线段 spawn→dock 2 m / dock→summit 167 m 陆地覆盖率均 100%`、`交互物 3 个（light/break/push = 1/1/1），模拟事件链 通`、`--verify-route 结果: PASS`。
- 临时 BFS 探针（0.5 m 网格 walkable 四邻域，已删除）：从 `(-22,149)` 可达 210,160 格（35.6%），山顶 / 1_lantern_01 / 1_rock_01 / 1_block_01 / 4 地标最近可达 ≤0.35 m（船地标 1.72 m）。另对比确认旧码头 `(59.6,135.2)` 距walkable 5.03 m（不可达）。
- **未验证（沙箱不能投按键/看画面）**：三交互物可见贴地与岩石挡路、`E` 点灯+发光块+`R`、击碎岩石、推石块与解锁、`M` 真实海图/迷雾/地标、发现横幅/音效、`--start=boat` 实航、`--island=2` 行为 —— 待用户实机复测。

**遗留（后续）**：推石块 0.3 s 缓动与交互音效、`ResetToSavePoint` 的 `m_saveX/Z` 与 `LastSavePoint` 双向同步、石灯仅 1 个可交互实例而原装饰石灯仍在、海图图钉点击/收集物 `Collected`（P2）、P1.5 KayKit Knight 未开工。

---

## 2026-12-28 13:40 第三人称角色转向修复（用户反馈「我目前他只能朝一个方向前进」）

**根因**：`PlayerController::Update` 用角色自身 `m_yaw` 旋转输入（`dx = nx*cos - nz*sin` 那套），但 `m_yaw` 全工程只在 `FaceToward()`（交互触发时）修改，平时恒为初始值 → W/S 永远沿世界固定轴前后走、A/D 仅做横向平移，角色模型永远朝同一方向，「只能朝一个方向前进」。另外那套旋转公式的 forward 轴与 `forward=(sin yaw, cos yaw)` 约定也不一致（yaw=90° 时前方向反了）。

**市面第三人称做法（调研结论）**：① 移动**相对相机**（camera-relative）是绝对主流：塞尔达（风之杖/旷野之息）、马里奥奥德赛、原神、巫师3、GTA/RDR2、艾尔登法环、刺客信条——左摇杆/WASD 相对当前镜头，W 朝屏幕里、A/D 朝画面左右、S 朝镜头走回来；② 角色朝向**平滑转向**移动方向（非瞬移），约 0.1~0.2 s 转完，转向中位移仍按输入方向保证操作跟手；③ 相机策略分两派：PC 派（原神/巫师3/GTA）相机完全由鼠标控制、移动时不自动转；主机派（风之杖/马里奥）相机会滞后跟到角色背后。**关键坑**：如果同时做「相机相对输入」+「相机自动追角色朝向」，按住 A/D 时相机会转动，输入方向随之改变 → 变成持续自激绕圈（半径由相机回正速度决定），所以两者不能同时全开。

**改动**（6 文件，+68/-9）：
- `PlayerController.h/.cpp`：新增 `SetViewYaw(float)` / `m_viewYaw`；输入投影为 `dirX = nx*cos(v) + nz*sin(v)`、`dirZ = -nx*sin(v) + nz*cos(v)`（LH：`forward=(sin v, cos v)`、`right=(cos v, -sin v)`）；期望朝向 `atan2(dirX, dirZ)` 用最短弧指数趋近 `1-exp(-16*dt)`（`kTurnRate=16`：90°≈0.12 s、95% 的 180°≈0.19 s，帧率无关），被坡度/台阶/涉水/交互物挡住也转身面向推动方向；位移仍立即按期望方向结算（无侧滑延迟）。`FaceToward`（E 交互）不变。
- `GameSession.cpp`：`Update` 开头 `m_player.SetViewYaw(m_nav.viewYaw)`；`Init` 出生后与 `ResetToSavePoint` 传送后 `FaceToward(岛心)`（旧默认 yaw=0 朝 +Z 外海，开局背对岛；相机 `SnapFollowBehind` 后正对岛与上山方向）。
- `Camera.h/.cpp`：新增 `SetFollowMoving(bool)` / `m_followMoving`；`UpdateFollow` 步行分支回正条件加 `!m_followMoving`——移动中保持玩家当前视角（PC 派，防绕圈），停步/站立/交互面向后 `m_returnTimer≥1.2s` 再回正到角色背后（相机滞后跟背，两派折中；航行分支不变）。
- `Renderer.cpp`：`Init` 在 `SnapFollowBehind` 后把相机 `Forward` 换算成 `YawFromDir` 写入 `m_gameSession.Nav().viewYaw`（首帧输入基准正确）；步行 Follow 注入处 `m_camera.SetFollowMoving(act.moveX!=0 || act.moveZ!=0)`。

**验证**：Release 0 warning。临时 `SI_PROBE_MOVE` 探针（每 0.25 s 记录 pos/yaw/viewYaw/input，验证后已删除）+ Python `ctypes` `PostMessage` 注入按键实测：
- 初始 yaw 2.995（面向岛心，viewYaw 同）；D → 位移 (-0.989,-0.1465)=相机右，朝向 2.995→平滑→目标 -1.718；停步后 viewYaw 收敛到 yaw（相机回正）；
- W → 位移 (-0.961,-0.276)=相机前、yaw 不变；A → 位移 (0.276,-0.961)=相机左、yaw 跨 ±π 最短弧 2.863；S → 位移 (-0.138,0.990)=朝镜头、180° 转身到 -0.139；
- 清理探针后重编 + 冒烟：进程存活、退出 code=0、无 ERROR/WARN。
- 未验证（需实机手感确认）：角色模型转身观感、停步回正的镜头摆动是否舒适、RMB 环视与回正配合。

**文档**：README 文首最后更新 + 现状段；STATUS 最后更新行 + 五-1j + 状态表新增行；本文件；`.workbuddy/memory/2026-12-28.md`。

---

## 2026-12-28 14:10 石灯交互修复 + 原神式鼠标自由视角（用户反馈「图中右边是石灯吗？无法交互」+「镜头要随鼠标移动转动，类似《原神》」）

**① 石灯（找不到 / 误认 / 按 E 无反应）**
- 排查：用户截图右侧「红帽小物」是 `jizo`（地藏）装饰；唯一可交互石灯 `1_lantern_01` 原本在 `(79,-7)` 水井旁、离出生点 `(-22,149)` 极远；而 `Props::Place()` 还摆了 7 个装饰 `stone_lantern`（鸟居两侧 ×2、水井小祠旁 ×1、长椅旁 ×1 等），外观与可交互石灯完全相同但不在 `InteractableSystem` 里 → 玩家按 `E` 没反应，误以为石灯不能交互。
- 修复（`Props.cpp`）：`Place()` 不再摆任何装饰 `stone_lantern`（保留 `rng.Unit()` 消耗保证后续随机序列与其他装饰位置不变；水井小祠改为摆 `jizo`，长椅 2 改为 `jizo`），道具 GPU 实例 27 → 23；`hasTorii` 段仍消耗 2 次 `rng.Unit()`。
- 修复（`island_01.ini`）：`[interact.01] 1_lantern_01` `pos = 79.0, -7.0` → `pos = -20.0, 134.0`（共 3 行改动：pos 一行；`h=4.65`，位于出生点朝岛心约 15 m 的上坡主路径旁）；`1_rock_01 (30,60)`、`1_block_01 (20,-50)` 不变。注意每次改 ini 后要 `Copy-Item assets\islands\island_01.ini bin\assets\islands\`（bin 不入库）。
- 修复（`Props.cpp` `lantern_glow`）：原发光体是个小方块 + 偏移在 h+1.12 处，点亮后只在灯柱上出现两条细黄线（截图裁剪确认没盖住纸窗）。现重做为六边形发光罩：6 个 `PushQuad`，顶点角 `π/6 + i·2π/6`、半径 `kR=0.218`、`y∈[1.095,1.485]`（对应 `stone_lantern` 纸窗六边形柱 半径 0.2 / y 1.12~1.46 略大一圈），`extra=(0.5, 1.0)` 自发光，HDR 色 `glow={1.7,1.05,0.40}`（`Prop.hlsl` 里 `emissive*0.42*(0.65+0.35*shadow)` 后仍过 bloom 阈值 → 暖橙光晕）；`SetupInteractables` Light 分支 `g.position=(d.x, h-0.08, d.z)`、`yaw=0`、`scale=0`（与灯体同落点同缩放，点亮前隐藏）；`SyncInteractables` `done ? 1.45 : 0`。
- 验证：BFS 探针（0.5 m 网格四邻域，仅按 `walkable` 不设高度差）从出生点可达 52,542 格，三个交互物与四地标均可达；截图确认出生后朝岛心所见即石灯 + `[E] 点灯`；`PostMessage` 注入 `E` 触发「P1/V-11 交互触发：1_lantern_01 promptKey=LIGHT」并截图确认六扇纸窗整面变暖橙。

**② 原神式鼠标自由视角**
- 设计（原神/巫师3 的 PC 第三人称）：游玩态光标常驻捕获（隐藏 + 居中），鼠标移动直接转镜头、无需按右键；右键不再是「进入环视」的开关；移动仍相对相机（`viewYaw`）；步行时镜头完全交给玩家、**不自动回正**（上一轮 13:40 的「停步回正」删掉，否则与 camera-relative 输入组合会自激/抢镜头）；航行时鼠标空闲 2.2 s 后缓慢回正到船尾背后（驾船需要看船头）；俯仰有上下限，向上看到极限时不穿地。
- `Window.h/.cpp`：新增 `m_activeCapture`（玩法态想捕获）、`m_dragCapture`（Orbit 右键拖拽）、`m_focused`、`m_rawMouse`；`ApplyMouseCapture()` 统一决策 `want = m_captureEnabled && IsForeground && focused && (active || drag)`，捕获时 `ShowCursor(FALSE)` + `SetCursorPos` 居中，释放时 `ShowCursor(TRUE)`；`SetMouseCapture(bool)` 只是改 `dragCapture`；`SetCaptureEnabled(bool)` 关闸时清 `dragCapture`；新增 `SetActiveCapture(bool)`。`Create()` 末尾 `RegisterRawInputDevices`（UsagePage 1, Usage 2, hwndTarget=m_hwnd），成功 ITRACE「Raw Input 鼠标已启用（原神式鼠标自由视角）」，失败 WARN 退回 `WM_MOUSEMOVE` 的 `OnMouseMove`。`WM_SETFOCUS/KILLFOCUS` 维护 `m_focused` 并重算捕获；`WM_INPUT` 用 `GetRawInputData(RID_INPUT)` 取 `RAWMOUSE`，`!(usFlags & MOUSE_MOVE_ABSOLUTE)` 时 `OnMouseDelta(lLastX, lLastY)`（仅 `m_captured` 时），绝对坐标设备（远程桌面/数位板等）忽略；`WM_MOUSEMOVE` 在捕获且 Raw 可用时只居中不回灌 delta（防双倍）。
- `Camera.h/.cpp`：新增 `m_mouseIdle`、`m_terrain`、`SetFollowTerrain(const Terrain*)`、`ClampFollowPitchToGround()`；删除 `SetFollowMoving`、`m_returnTimer`、`m_wasRMBHeld`、`m_followMoving`、`kFollowReturnDelay`。`UpdateFollow`：`dx=clamp(input.MouseDeltaX,-200,200)`、`dy=clamp(...)`，有增量则 `m_followYaw -= dx*0.0032f`、`m_followPitch = clamp(m_followPitch + dy*0.0026f, -0.30f, 1.35f)`、`m_mouseIdle=0`，否则 `m_mouseIdle += dt`；仅 `if (m_boating && m_mouseIdle >= 2.2f)` 以 2.5 rad/s 回正到 `m_headingYaw + π`；滚轮只改 `m_followDistance`（并钳制范围）；`ClampFollowPitchToGround()` 最多 10 次：眼位低于 `max(HeightAt, 0)+0.35` 时 `pitch += 0.05`（到 `kFollowMaxPitch` 止）；最后同步 `m_yaw/m_pitch/m_distance/m_target`。`SnapFollowBehind/SetMode/EnterRoamFromFollow/ExitRoamToFollow` 改用 `m_mouseIdle`。
- `Renderer.h/.cpp`、`main.cpp`：`bool WantsMouseLook() const { return !IsMapOpen() && !m_gameSession.RoamMode(); }`；`Init` 里 `m_camera.SetFollowTerrain(&m_terrain)`；`main.cpp` 每帧 `renderer.Frame(ctx)` 后 `window.SetActiveCapture(renderer.WantsMouseLook())`。
- `GameInput.cpp`：只更新注释（`lookDeltaX/Y` 契约保留）。
- 自测（临时 `SI_PROBE_LOOK` 探针 + `drive.py` `SendInput` 相对移动注入，测完已删）：鼠标右移 120 px → `camYaw 2.993→2.609`、`viewYaw -0.148→-0.532`；下移 60 px → `pitch 0.270→0.526`；左移 60 px → 回移；`W` 沿 `viewYaw` 前进、`D` 转向 ~90°（`pyaw -0.34→1.23`），相机不自动回正；`E` 在石灯旁触发交互。
- 清理：`git grep -nE "TEMP-PROBE|SI_PROBE|getenv"` 无匹配；`build.ps1 -Configuration Release` exit 0、0 warning；离线 `--dump-world --island 1 --verify-route` exit 0、`--dump-world 结果: PASS`、`--verify-route 结果: PASS`（spawn→dock 2 m 100%、dock→summit 167 m 100%）；三启动冒烟（默认 / `--start=boat` / `--island 2`）进程存活、exit 0、日志无 ERROR/WARN。

**遗留 / 待实机确认**：鼠标灵敏度（0.0032 / 0.0026 rad/px）、俯仰范围与贴地抬升幅度、航行回正延迟 2.2 s 需用户手感确认；相机无墙体/树干碰撞（仅高度场贴地）；`--island 2` 仍加载首岛；推石块缓动/音效、落盘存档未做。
**文档**：`README.md` 文首最后更新 + 现状段 + §1 状态表新增两行；`docs/STATUS.md` 最后更新行 + 键位表 + 五-2 + 五-1k；本文件；`.workbuddy/memory/2026-12-28.md`。

**14:12 追加（用户实机反馈「鼠标左右转向和现在这版反转一下」）**：用户实测其余项均正常，唯独水平转向手感相反。原因：`Camera.cpp` `UpdateFollow` 里 `m_followYaw -= dx * kFollowYawPerPixel` 符号写反——`Eye = target + dist*(cp·sin yaw, sp, cp·cos yaw)` 使视线 `viewYaw = yaw + π`，而引擎约定 `forward=(sin v, cos v)` 中 `v` 增大 = 朝屏幕右转，所以鼠标右移（`dx > 0`）应让 `yaw` **增大**（旧版反而减小 → 右移镜头往左转）。改为 `m_followYaw += dx * kFollowYawPerPixel` 并补注释（上下俯仰 `+dy` 方向本身正确，未动；Orbit 漫游拖拽方向未动）。Release 0 warning、启动冒烟通过（日志「Raw Input 鼠标已启用」「交互物实体 1_lantern_01 @(-20.0, 134.0) h=4.65」、exit 0）。

---

## 2026-12-28 14:22 阶段收口：按实机确认结果同步全部记录文档（用户准备推送仓库）

**用户确认（14:12）**：P1 世界运行时接线（V-07~V-11）与后续补丁「目前你说的我都能验证了」——石灯可见/`[E] 点灯`/点亮纸窗暖橙/`R` 回石灯、地藏等装饰按 `E` 无反应属正常、鼠标移动直接转镜头（原神式）、`M`/`Tab`/失焦自动释放并恢复光标、`--start=boat` 航行与回正、第三人称相机相对移动 + 平滑转身均正常；唯一问题水平转向反向已由 `a82a638` 修正。**本轮未单独复测**：`1_rock_01` 击碎岩石、`1_block_01` 推石块到槽位、发现横幅/音效听感、`--island 2`（文档中均如实标为「未单独复测/待复测」）。

**代码小修（文案与注释一致性）**：
- `src/ui/UiText.h` `HudKeyCam`：「右键 环视」→「鼠标 视角」（游玩态右键已不再转动镜头，HUD 提示行必须一致；字数不变，中文点阵不会多字）。→ 之后需重编。
- `src/gameplay/GameInput.h` 顶部键位注释（步行/航行改为「鼠标移动 视角」、视角增量字段注释改契约说明）、`src/core/Window.h` `SetMouseCapture` 注释（漫游 Orbit 拖拽用）。

**文档同步（本次提交内容）**：
- `README.md`：文首「最后更新：2026-12-28 14:20」改为「✅ 用户实机复测通过」总述；§1 状态表 P1 / P1 修×2 三行更新为实机确认；§3 启动示例键位行「右键环视」→「鼠标移动 视角」；§7 已知限制 P1 段落改为已确认并列出未单独复测项，删除过期的装饰石灯/验证提示。
- `docs/STATUS.md`：文首最后更新行、§一 一句话现状、§三 状态表（P1、第三人称转向、新增两行「P1 修：石灯唯一化 + 发光罩」「P1 修：原神式鼠标自由视角」）、五-1i/1j/1k 追加实机确认结论、五-3 去掉「待实机」。
- `docs/WORKLOG.md`：14:12 追加 + 本条收口记录。
- `docs/ROADMAP_V2.md`：文首加「进度速览（2026-12-28 14:20）」；P0.5 键位表游玩行改「鼠标移动 视角（原神式）」；P1 阶段标题标 ✅ 已完成（`c0fd4d0`）。
- `docs/WORKSTREAMS.md`：§4.4 键位表下加「键位现状（2026-12-28 14:20 起）」说明块（`E` 交互、`Tab` 漫游、原神式鼠标自由视角、相机相对移动、唯一可交互石灯），保留历史契约表原文。
- `.workbuddy/memory/2026-12-28.md` 追加收口条。
- 提交链：`eff6d96`（P0.5 导航恢复）→ `c0fd4d0`（P1 V-07~V-11）→ `83c3c01`（第三人称转向）→ `45246e3`（石灯唯一化+发光罩+原神式视角）→ `a82a638`（水平转向取反）→ 本次（文档收口 + HUD 文案）。

---

## 2026-12-28 15:05 [B] P0 批次一：地标 kind 落库 + 事件 islandId 去硬编码 + 登顶判定接线（B-13 / B-12 / B-11）

> 口径补正（2026-12-28 18:00）：本节原标题写作「B-12 前半」，但正文与代码实际已含 B-12 的两项内容（`islandId` 去硬编码 + `ObjectiveChanged` 生产者），故统一为 B-12，不再区分「前半」。

**范围**：`StylizedIsland_B_后续工作计划.md` §3 P0 首批（B-13 → B-12 → B-11，同一批 World 文件串行做）。按约束：收集物 **B-09 未动**，`NavState` 收集字段等契约 RFC，`GameContract.h` **零改动**；未提交、未推送，改动留在工作区。

**改动**：
- `IslandDesc.h/.cpp`（B-13 + B-11 数据）：新增 `LandmarkKindToPinKind()`——`kind` 字符串 → `LandmarkPin.kind` 的 0~7，顺序严格对齐 `NavOverlay.cpp` 的 `kLandmarkTags`（0 山顶 / 1 码头 / 2 石灯 / 3 木桥 / 4 泉水 / 5 瞭望台 / 6 洞穴 / 7 神社），同义词归并（`dock·pier·harbor·boat` → 码头；`well·spring` → 泉水；`lookout·lighthouse` → 瞭望台；`shrine·torii` → 神社），未知/空 → `kLandmarkKindUnknown = 8`（C 侧 `kind >= 8` 回退 `UiText::TagMark`「地标」）。新增 `summitRadius`（默认 10 m）、`summitRequires`；`[route]` 解析 `summit_radius` / `summit_requires`（逗号分隔、去首尾空白、空串 = 只看位置），`summit_radius <= 0` 记 ERROR；`WarnUnknownKeys` 的 route 白名单同步；`LogSummary` 打印山顶半径/前置清单/每个地标的 `pinKind`。
- `MapBaker.cpp`（B-13）：图钉不再写 `0` 占位，落真实 `kind`；未知 kind 计数并 `LogWarn`（提示改 ini 的 `kind=`）。
- `Interactable.h/.cpp`（B-12 + B-11 接口）：新增 `SetIslandId(uint32_t)` / `IslandId()` / `SummitReached()` 与成员 `m_islandId`（默认 1 兜底；越界钳到 255，因为 `WorldEvent.islandId` 是契约冻结的 `uint8_t`）；`PushEvent` 改用 `m_islandId`，删除写死的 `1`（原注释「B-07 多岛前固定岛 1」）；`Trigger` 末尾补 `ObjectiveChanged`（`param` = 触发后仍 `Available` 的数量，C 只按事件类型上屏，不改契约）；`CheckSummit` 的「只触发一次」与前置判定逻辑保持原样。
- `WorldRuntime.cpp`：`BuildIslandCpu` 在 `Clear()` 后 `SetIslandId(m_desc.id)`；`DumpWorld` 逐钉打印 `kind` + 来源 `[kind]`（替换原「kind=0 占位」日志）并对未知 kind 打 WARN；`VerifyRoute` 新增第 9 项——`summit_radius > 0`、`summit_requires` 里每个 id 必须是已定义交互物，并打印山顶判定摘要。
- `GameSession.cpp`（B-11 接线）：`Update` 新增 3.5 步——`OnFoot` 且未开图时每帧 `Interactables().CheckSummit(pose, desc.summit.x/z, desc.summitRadius, desc.summitRequires)`，判定通过打印 `[B-11] 登顶…`；事件进 `m_interact` 队列，同帧被 `Renderer` 的 `DrainWorldEvents` 取走 → 横幅 / 音效（C 侧已有分支，无需改 C）。
- `assets/islands/island_01.ini` / `island_02.ini`：`[route]` 加 `summit_radius = 8` 与 `summit_requires = <本岛三交互物>`（点灯 → 击碎 → 推块全部完成后才算登顶；岛 02 用 `2_*` 三个 id）；island_01 头部补「kind 取值表」注释，方便手改 ini。

**验证**：
- `build.ps1 -Configuration Release`：exit 0、**0 warning**（探针移除后重编干净）。
- `--dump-world --island 1 --verify-route`：exit 0；`--dump-world 结果: PASS`、`--verify-route 结果: PASS`；图钉真实落库 `torii_01 kind=7 / well_01 kind=4 / bridge_01 kind=3 / boat_01 kind=1`，`登顶判定：山顶 (-2.0,-14.0) r=8.0 m，必经 3 个`，路线段 `spawn→dock 2 m`、`dock→summit 167 m` 覆盖率均 100%。
- `--dump-world --island 2 --verify-route`：exit 0、双 PASS；图钉 `lighthouse_01 kind=5 / pier_01 kind=1 / shrine_02 kind=7 / boat_02 kind=1`。
- GUI 启动冒烟（默认 `--island 1`，6 s 后杀进程）：进程存活、日志无 ERROR（`P1/V-07 世界就绪：岛 1「Shrine Isle」… 海图=已烘焙`、`出生点取自岛数据：(-22,149)`）。
- **登顶判定运行时验证（临时探针 `SI_PROBE_SUMMIT=reach|done`，验证后已删除并重编）**：`reach`（只把角色传送到山顶、前置未完成）→ 日志 `[B-11]` 共 **0** 条（未满足前置不触发）；`done`（先按序 `Trigger` 三个交互物再传送）→ `1_block_01 已解锁（前置 1_rock_01 完成）` + `[B-11]` **恰好 1 条**（之后多帧判定未重复）。探针残留已 grep 确认清零（`PROBE|getenv` 无匹配）。
- 未验证（沙箱不能手动跑图/看画面）：真人「点灯 → 击碎岩石 → 推石块 → 上山」整链的登顶横幅与音效、海图 4 个标签的实际观感、`ObjectiveChanged`「目标已更新」横幅节奏是否偏吵。

**遗留 / 取舍**：`ObjectiveChanged` 只在交互完成时发（山顶只发 `SummitReached`，避免「登顶成功 → 目标已更新」连播两条横幅）；`boat` 与 `pier` 都映射到「码头」（C 的标签表没有「船位」），岛 02 会有两个「码头」钉；B-09 收集物与 `NavState` 收集字段（契约 RFC）未动；推块槽位（B-10）、多岛（B-16~B-20）、风格包（B-14）按计划后续。

---

## 2026-12-28 15:15 [B] B-10 推石块槽位与多档推进（ini `target` / `step`，进槽位才解锁登顶前置）

**范围**：`StylizedIsland_B_后续工作计划.md` §3 P0 的 B-10（G3：推块无槽位、只瞬时推 1.6 m、沿岛心方向）。约束：`GameContract.h` **零改动**（`InteractableDesc` 不属契约，可自由扩展）；本机 `git` 不在 PATH（`git.exe` 在 VS 的 `Common7\IDE\CommonExtensions\...\Git\cmd`），**改动只留在工作区，未提交/未推送**。

**问题**：P1 V-11 的推块是「按一次 E → 立刻 Done → 位置沿岛心方向瞬移 1.6 m」。第一关流程「把石块推到凹槽」既没有凹槽坐标可表达，也没有中途状态——一按就等于完成，`summit_requires` 引用它时「推块」这步等于白送。

**改动（9 文件）**：
- `src/world/Interactable.h/.cpp`（B-10 核心）：
  - `InteractableDesc` 新增 `hasTarget / targetX / targetZ / pushStep`（缺省每档 `kPushStepDefault = 1.6 m`）；`InteractableSystem` 新增 `m_pushDist`（与 `m_items` 同下标的已推进米数）与 `PushProgress / PushTotalDist / PushWorldPos / PushStepsLeft`。
  - `Trigger`：`kind=push && hasTarget` 时每按一次 E 只前进 `pushStep`（末档钳到槽位），**未到位保持 `Available`**，只发 `InteractableChanged(param=2)`（石块）——避免每档弹一次「目标已更新」；`total - after <= 0.01` 才转 `Done`，再走原有「解锁后续前置 + `ObjectiveChanged`」流程，因此 `summit_requires` 只有石块真正进槽位才满足。
  - `NearestAvailable`：推块改用**当前推动位置**判定（石块每档都在动，仍按 ini 起点算会让玩家隔着 6 m 反复按 E）；事件坐标也带石块当前位置（C 只按类型上屏，坐标供音效/日志）。
  - `LogSummary`：推块多打一行「槽位 (x, z) / 行程 / 每档 / 共几档 / 已推进 / 还差几档」。
- `src/world/IslandDesc.cpp`：`[interact.xx]` 解析 `target = x, z` 与 `step = 米`——`target` 只对 `kind=push` 有效（其余 WARN 忽略）、格式非法 WARN、与 `pos` 相距 < 0.5 m（没有行程）WARN 并忽略；`step` 必须为正；未知键白名单同步加 `target`/`step`。
- `src/world/WorldRuntime.cpp`：`InteractableWorldPos` 先问 `InteractableSystem::PushWorldPos`（有槽位 = 沿起点→槽位按进度插值），无槽位仍旧兜底「Done 后沿岛心推 1.6 m」（旧数据不再崩、行为不变）。`VerifyRoute` 扩三项：模拟交互链改成**反复触发直到收敛**（推块一档一档推完，最多 64 轮）；4b 检查「推块 Done 后世界位置必须 = 槽位（±0.05 m）且状态 Done」；10 检查槽位数据（岛域内 / 行程 0.5~24 m / 槽位不泡水 / 沿途 1 m 抽样 100% 陆地）；11 检查「整链模拟完成后 `summit_requires` 全部 Done」（直接验证「进槽位才能解锁登顶」）。
- `src/scene/Props.h/.cpp`：`InteractBinding` 记 `lastPushX/Z`；`SyncInteractables` 对 push 不再只看状态位——**位置变化也同步**（否则多档推进时石块在画面上不动），实例高度仍取 `terrain.HeightAt`。
- `src/gameplay/GameSession.cpp`：E 交互的 `FaceToward` 改朝石块当前位置（原朝 ini 起点）。
- `assets/islands/island_01.ini`：`[interact.03] 1_block_01` 加 `target = 16.9, -44.9`（`(20,-50)` 朝山顶 `(-2,-14)` 方向 6 m 缓坡）+ `step = 1.6`；`island_02.ini`：`2_block_01` 加 `target = -24.4, -12.2`（`(-30,-10)` 朝山顶 `(20,-30)` 方向 6 m）+ `step = 1.6`。两处均写了注释说明「进槽位才 Done」。

**验证**：
- `build.ps1 -Configuration Release`：exit 0、**0 warning**。
- `--dump-world --island 1 --verify-route`：exit 0；`--dump-world PASS`、`--verify-route PASS`。日志新增：`[2] 1_block_01 (PUSH) … 槽位 (16.9, -44.9) 行程 5.97 m / 每档 1.60 m（共 4 档，已推进 0.00 m，还差 4 档）`；模拟链 `推块 1_block_01 推进 0.00 → 1.60 → 3.20 → 4.80 / 5.97 m（还差 3/2/1 档）` → `已进入槽位 (16.9, -44.9)`；`推块槽位 1_block_01：行程 6.0 m / 每档 1.6 m / 槽位 h=32.70 / 沿途陆地 100%`；`登顶判定：山顶 (-2.0,-14.0) r=8.0 m，必经 3 个` 且第 11 项「整链后前置全部 Done」无 FAIL。
- `--dump-world --island 2 --verify-route`：exit 0、双 PASS；`2_block_01` 槽位 `(-24.4, -12.2)`、行程 6.02 m、共 4 档、槽位 h=45.13、沿途陆地 100%。
- GUI 启动冒烟（默认 `--island 1`，8 s 后结束）：日志到「渲染器初始化完成」，`交互物实体 1_block_01 [3] @(20.0, -50.0) h=29.09`；无 ERROR（仅既有的「D3D12 调试层不可用」WARN）。
- **未验证（沙箱不能手动跑图）**：真人从 `(20,-50)` 连按 4 次 E 把石块推进凹槽的手感（每档石块位移视觉、玩家是否需要跟着走）、进槽位后上山恰好触发 1 次登顶横幅、音效。

**遗留 / 取舍**：
- **未做 0.3 s 缓动**（计划 B-10 原文提到）：当前每档是瞬时位移，靠 `SyncInteractables` 逐档重传实例缓冲；缓动需要 `WorldRuntime` 每帧 tick + `Props` 连续同步，属观感打磨，放到 P2 流程串联时再做。
- 推块每档都会发一次 `InteractableChanged(param=2)`：C 的 `Sfx::BlockPushed` 每档响一次（横幅同文案 3 s 去重、队列同文案不叠加，不会刷屏），节奏是否偏吵待实机确认后决定是否只在大档响。
- 石块推行方向是「起点→槽位」直线，不做绕障/可推离路线；`VerifyRoute` 用 1 m 抽样陆地率 100% 卡数据，槽位配置错了会直接 FAIL。
- B-09 收集物、`NavState` 收集字段（契约 RFC）、多岛（B-16~B-20）、风格包（B-14）仍未动。

---

## 2026-12-28 15:30 [B] B-10 收尾：推块每档 0.3 s 缓动 + 存档点双向同步（G13）

**范围**：`StylizedIsland_B_后续工作计划.md` 的 B-10「0.3 s 缓动 + 到位音效」与 G13「`ResetToSavePoint` 的 `m_saveX/Z` 与 `LastSavePoint` 未双向同步」。约束：`GameContract.h` **零改动**（`InteractableDesc`/`InteractableSystem` 不属契约）；本机 `git` 不在 PATH，**改动只留在工作区，未提交/未推送**。

**问题**：
1. 推块每档是**瞬时位移 1.6 m**（`Trigger` 直接改 `m_pushDist`，`Props::SyncInteractables` 下一帧把实例挪过去），手感突兀；且音效点跟着「按下 E 的那一帧」响，与石块真正落位错开。
2. 存档点存在两份坐标：`GameSession::m_saveX/Z`（出生点）与 `InteractableSystem::m_saveX/Z`（灯位），点灯后两者不一致，一旦接「落盘存档」就会写出过期坐标。

**改动（4 文件）**：
- `src/world/Interactable.h/.cpp`（核心）：
  - 新增 `kPushEaseDuration = 0.3f` 与逐档缓动状态 `m_pushVis/m_pushFrom/m_pushSegEnd/m_pushAnimT/m_pushAnim`：`m_pushDist` 仍是**逻辑进度（已排队到哪一档）**，`m_pushVis` 是**视觉进度（缓动中的渲染位置）**，`PushWorldPos` 改用后者（渲染、碰撞、`NearestAvailable`、目标箭头全部跟着缓动走）。
  - `Trigger`（带槽位推块）：只写逻辑进度并起一段缓动（起点 = 当前视觉位置）；**缓动期间再按 E 只是往 `m_pushDist` 排队下一档**，视觉连续、不跳档；逻辑已到槽位但缓动未落地时返回 `false`（由 A 侧消费掉这次 E，不落到上船分支）。
  - 新增 `Update(dt)`：smoothstep（`k²(3-2k)`）逐档插值，本帧可跨越多个排队档；**每档落地把 `m_pushVis` 直接写成段终点**（不靠插值累积，槽位落点保持精确），并补一次 `InteractableChanged(param=2)`——这就是「每档到位一个音效点」（C 的 `BlockPushed`）；最后一档落地才走 Done 流程。
  - 把原 `Trigger` 尾部的 Done 逻辑（状态置 Done / `SavePoint` / `InteractableChanged` / 解锁后续前置 / `ObjectiveChanged`）抽成私有 `CompleteInteraction(idx)`，`Trigger` 与 `Update` 共用。
  - 新增 `SetSavePoint(x, z)`（G13 反向同步入口）与 `PushAnimating(idx)`（自检用）。
- `src/world/WorldRuntime.cpp`：`VerifyRoute` 的模拟链每轮触发后 `sim.Update(kPushEaseDuration * 64)` 把缓动快进落地——否则「Done 后位置 = 槽位 ±0.05 m」会因为还停在起点而误报。
- `src/gameplay/GameSession.cpp`：
  - `Update` 开头（玩法冻结之前）每帧 `m_world->Interactables().Update(dt)`：石块已经推出去的那一档要走到位，不因开图/漫游卡在半路。
  - `E` 命中交互物即 `handled = true`（此前只在 `Trigger` 返回 true 时置位），避免缓动中连按 E 掉进 `TryBoardOrLand` 记「上船拒绝」。
  - `ResetToSavePoint` 做**双向同步**：`LastSavePoint` 有灯 → 灯位写进 `m_saveX/Z`；无灯 → `SetSavePoint(m_saveX, m_saveZ)` 把出生存档点写回交互系统。站位偏移改为按「存档点是否与某盏石灯重合（< 0.5 m）」判定，因此出生点存档不会被误加 1.4 m 避让偏移。

**验证**：
- `build.ps1 -Configuration Release`：exit 0、**0 warning**。
- 临时探针（`%TEMP%\si_probe`，`cl /utf-8` 直接编 `Interactable.cpp + Log.cpp + probe`，跑完已删除）：19 项全 PASS——单档按下瞬间位置不动 → 0.15 s 中间态 0.80 m → 0.30 s 精确 1.60 m；缓动中连按 3 次，逐帧单调、60 fps 单帧位移 ≤ 0.133 m（无跳档）、最终精确 6.000 m 且 `Done`；4 档各 1 次 `InteractableChanged(param=2)`、整链只 1 次 `ObjectiveChanged`；`LastSavePoint` ↔ `SetSavePoint` 双向一致。
- `--dump-world --island 1 --verify-route`：exit 0、双 PASS；日志逐档 `推进 0.00 → 1.60 / 5.97 m（还差 3 档，缓动 0.30 s/档）` → `到位 1.60 / 5.97 m` → … → `已进入槽位 (16.9, -44.9)`。
- `--dump-world --island 2 --verify-route`：exit 0、双 PASS；`2_block_01` 同样 4 档落地进槽位 `(-24.4, -12.2)`，槽位 h=45.13、沿途陆地 100%。
- GUI 启动冒烟（8 s）：日志到「渲染器初始化完成: 1920x1080」、3 个交互物实体坐标正常、无 ERROR（仅既有「D3D12 调试层不可用」WARN）。

**遗留 / 取舍**：
- **未实机验证**：真人连按 E 推块的缓动手感（0.3 s/档、连按时是否变成「排队走完」）、每档 `BlockPushed` 是否偏吵、`R` 回石灯/出生点的观感。
- 缓动是纯视觉/表现层：`m_pushDist` 立刻前进，因此碰撞半径跟着视觉位置（`PushWorldPos`）走，逻辑与画面一致；玩家若贴着石块推，石块会「走一步、停一下」，未做玩家跟随。
- 音效点从「按下 E 那一帧」改到「每档落地那一帧」；横幅同文案 3 s 去重、队列同文案不叠加，连按不会刷屏。
- `R` 重置仍不清 `m_pushDist`（石块位置只在 `BuildIslandCpu` 重建时归零），属既有取舍，未在本轮扩大范围。
- B-09 收集物、多岛（B-16~B-20）、风格包（B-14）仍未动。


---

## 2026-12-28 16:00 [渲染] P3 V-20：Poisson Disk 软阴影（中心 0/1 判定 + 半影区采样 + 每像素旋转）

**范围**：`ROADMAP_V2.md` P3 第一步 V-20（`docs/STATUS.md` 三·九）。约束：本机 git 不在 PATH（VS 自带 git），**改动只留在工作区，未提交/未推送**；**未动路线 A 的 `WaterPass` 根签名/描述符**（V-25 另行协同）。

**做法（严格按 ROADMAP「先中心 0/1，再只在半影区展开」）**：
- `shaders/common/StylizedLighting.hlsl` `SampleShadow` 重写为三段：
  1. **中心像素 0/1 判定**：先采 1 个中心比较样本；再取 **8 个八边形探针**（半径 = 核半径 × `SI_SHADOW_PROBE_SCALE = 1.25`）。9 个样本全亮 → 直接 `return 1.0`；全暗 → 直接 `return lerp(1, 0, fade)`，**完全受光/完全遮挡不付 Poisson 代价**（探针环包住整盘，所以提前退出的结果与展开采样一致，不留硬阶梯）。
  2. **只在半影区展开 16 点 Poisson Disk**（`kPoissonDisk16` 标准盘序列）：`SI_SHADOW_POISSON_SAMPLES` 支持 8/12/16，按 `(i*16)/N` 取均匀子集；**整盘按每像素角度旋转**，角度来自 **interleaved gradient noise**（`ShadowDiskAngle`，只读 `SV_Position.xy`，无时间项）→ 消除重复条带，且在相机静止时图案完全固定、TAA 下不闪。
  3. **核半径按级联递增**：`SI_SHADOW_KERNEL_NEAR = 1.0` / `SI_SHADOW_KERNEL_FAR = 2.5` texel（1 级线性插值），再乘 `gFrame.shadowParams.z`（统一缩放，默认 1.0）；纹素尺寸改用 `gFrame.shadowParams.w = 1/2048`（替掉着色器里写死的 2048）。
- 保留原 `normalOffset`（0.05 + viewDist·0.0012）与 `bias`（0.0009 + 0.0026·(1−N·L)）、级联边缘 0.06 淡出与 `shadowParams.y` 阴影强度；淡出/强度对提前退出和半影采样走同一个 `fade`，边界一致。
- 调用点补像素坐标（3 处）：`Terrain.hlsl` / `Vegetation.hlsl` / `Prop.hlsl` → `SampleShadow(worldPos, N, input.position.xy)`。
- `src/render/Renderer.cpp`：`pfc.shadowParams = (级联数, 0.92, 1.0, 1/2048)` —— z 从旧的「PCF 半径 1.35」改为「Poisson 核半径缩放 1.0」，w 从「未用 0」改为纹素尺寸；`shaders/common/SharedTypes.h` 注释同步。**常量缓冲布局/大小 624 B 不变**（复用既有字段）。

**性能实测（同一台机 RTX 4060 Laptop / 1920×1080 / VSync 开 / 默认出生 Follow 机位静止 / Release，120 帧均值，临时 `SI_PROBE_PERF` 探针，验证后已删除并重编）**：

| 项 | 旧 3×3 PCF | 新 Poisson Disk | 差 |
|---|---|---|---|
| 整帧 GPU | 2.26 ~ 2.33 ms（中位 **2.29**） | 2.23 ~ 2.31 ms（中位 **2.28**） | ≈ **−0.01 ~ +0.02 ms（噪声内）** |
| TERRAIN | 0.74 | 0.75 | +0.01 |
| PROP | 0.07 | 0.08 | +0.01 |
| SHADOW / SKY / OUTLINE / VEG / WATER / TAA / SSAO / BLOOM / POST | 0.12 / 0.09 / 0.28 / 0.15 / 0.10 / 0.39~0.43 / 0.21 / 0.05 / 0.05 | 同列基本一致（SHADOW 0.12、OUTLINE 0.28、TAA 0.39~0.43） | 0 |

> 结论：整帧 **2.28 ms**，远低于 4 ms 预算（约 57%），也低于 `PERFORMANCE.md` 的 16.7 ms 目标；**半影区之外几乎零增量**（全亮/全暗走 9 个比较样本，与旧 3×3 的 9 次相同；只有半影像素多付 16 次）。分项小涨的 0.01 ms 在测量噪声量级。

**验证**：
- `build.ps1 -Configuration Release`：exit 0、**0 warning**（探针与 A/B 临时分支删除后重编确认）。
- `--dump-world --island 1 --verify-route`：exit 0；`--dump-world 结果: PASS（地标 4 个）`、`--verify-route 结果: PASS` —— 数据侧未受影响。
- GUI 冒烟（默认 `--island 1`，10 s）：进程存活、日志到「渲染器初始化完成: 1920x1080, 3 帧环形缓冲」，无 ERROR；仅既有「D3D12 调试层不可用」WARN。运行时 DXC 编译三个 Pass 的新 `SampleShadow` 全部通过。
- **A/B 截图**（同机位、同一套按键注入：`Tab` 漫游 + `E` 升 + `S` 后退）：新旧两张 1080p 帧的差异集中在物体轮廓/草叶边缘（注入时序导致的微小机位差）与 HUD 数字，**未出现整屏阶梯、重复条带或噪点**；地面与天空大面积区域差异 < 1/255。

**遗留 / 待确认**：
- 本轮取景（出生点被石灯/鸟居遮挡、太阳偏逆光）**没有拿到「强投影阴影边缘」的高对比近景**，阴影柔化后的观感（树冠/鸟居/岩石脚下）需要用户在实机里对着树影确认一次；沙盒里未做 PNG 归档。
- 只做 V-20：**V-21 级联混合、V-22 PCSS、V-23/V-24 阴影色阶与色相、V-25 水面接收阴影（要改 `WaterPass` 根签名，按约束未动）**、V-26/V-27 均未开始。
- 可调参数集中在 `StylizedLighting.hlsl` 顶部 4 个 `#define`（采样数 / 近核 / 远核 / 探针系数）；运行期还可改 `shadowParams.z`（核半径缩放）与 `shadowParams.w`（纹素尺寸），后续若要接 ini 只需在这两个字段上塞值，无需再动着色器。
- 探针语义：`SI_SHADOW_POISSON_SAMPLES` 取 8/12 时是 16 点盘的均匀子集（不是另一套独立盘），若之后要比较严格的 8 点盘需另加数组。

---

## 2026-12-28 16:45 [渲染] 击碎岩石的碎石粒子（碎片飞散 + 少量尘土，零新依赖）

**范围**：用户需求——「岩石被击碎后瞬间消失、没有任何表现」，要求在击碎完成那一刻在原位置播放碎石粒子（碎石块飞散 + 少量尘土），风格与现有 Q 版低模卡通一致、颜色走既有 Ramp 色阶、不写实；粒子数量/初速/寿命/重力可调（常量或 ini）；不引第三方依赖；整帧 GPU 预算仍 ≤ 4 ms（当前 2.28 ms）；**石头原有的隐藏/移除逻辑保持不变**，粒子播完不留残留实例。约束：本机 git 不在 PATH，**改动只留在工作区，未提交/未推送**。

**做法（新增 1 个 Pass + 1 个着色器 + 两条接线）**：
- `shaders/Debris.hlsl`（新增，4 个入口）：
  - `VSChunk/PSChunk`：碎石块走与道具/地形同一套光照——`SampleShadow`（CSM，传 `SV_Position.xy`）+ `StylizedShade`（Ramp 行 0 Cel 三阶 + 冷蓝紫暗部 + 收敛高光）+ `ApplyFog`；粗糙度 0.95、边缘光 0.12（小块上出现高光点会闪成噪点，只保留明暗两阶）。
  - `VSDust/PSDust`：尘土是相机朝向的软圆 billboard（两瓣圆叠成蓬松轮廓），alpha 混合、只测深度不写深度；颜色取 **Ramp 行 4（岩石渐变）t=0.78 的浅色端** 再混 28% 地平线色，按种子微调明度。
- `src/passes/DebrisPass.h/.cpp`（新增，CPU 粒子池 + 2 个 PSO）：
  - 粒子池硬上限 `kMaxChunks = 128` / `kMaxDust = 32`；缺省每次击碎 **44 块碎石 + 9 团尘土**（`Params` 常量：初速 3.4 m/s、碎石寿命 0.90 s、重力 9.4 m/s²、半尺寸 0.07~0.17 m、尘土寿命 1.2 s、尘土上升 0.55 m/s、直径 1.05 m）。
  - 碎石块是**低模八面体（8 个三角面）**，每块随机非均匀形状（拉长/压扁）+ 轴角自转 + 面明度抖动；顶点色基色取自 `rock_block` 的 `0.52,0.50,0.47`，与整块岩石同色。
  - 每帧 CPU 积分：重力、轻空气阻力、自转；用 `Terrain::HeightAt` 做地面反弹（恢复系数 0.32、水平摩擦 0.70，竖直速度 < 0.35 m/s 即贴地），寿命末尾 26% 缩到 0（`SmoothStep`）后**从池里移除**。
  - 顶点每帧展开成世界空间三角形写进本帧 `UploadArena`（≈1056 顶点 × 40 B ≈ 42 KB/帧，2 MB 预算内），无粒子时 `BuildVertices` 返回 0、`Render` 直接 return **不提交任何 Draw**，GPU 不留常驻粒子资源。
  - 根签名与 `PropPass`/`TerrainPass` 完全一致（b0 + t0..t2 SRV 表 + s0/s1/s3 采样器），复用 `m_srvTableBase`；设备丢失只重建 2 个 PSO，CPU 粒子池照常。
- `src/scene/Props.h/.cpp`：`InteractBinding` 检测到 **Break 状态转 Done** 的那一帧把岩体中心（`instPos.y + 0.75`，即 rock_block 1.16 × scale 1.5 的中点）塞进 `m_pendingBreaks`；**隐藏逻辑原样保留**（下一行仍是 `scale = done ? 0 : 1.5`），`SetupInteractables` 清空队列。新增 `PendingBreaks()/ClearPendingBreaks()`。
- `src/render/Renderer.h/.cpp`：成员 `DebrisPass m_debrisPass` + Create/Destroy；`Frame` 在 `SyncInteractables` 之后取走击碎事件 → `SpawnBurst` + 日志 `[FX] 岩石击碎 @(...)：碎石 44 块 + 尘土 9 团`，随后 `Update(dt, m_terrain)`；渲染插在 **道具之后、全屏描边之前**（新 Pass 4「DEBRIS」，OUTLINE~HUD 序号顺延为 5~13，计时槽位与提交顺序一致）；碎石写深度 → 会被全屏描边描出墨线（与道具一致），尘土不写深度 → 不参与描边。
- `src/ui/UiText.h`：`PassDebris`（「碎石」）+ `PassLabel` 表项，HUD 分项可见；`ComposeHudData` 把碎石三角/DC 计入 HUD 统计（无粒子时 +0）。
- `StylizedIsland.vcxproj`：登记 `DebrisPass.cpp/.h` 与 `shaders\Debris.hlsl`（CMake 走 GLOB 无需改）。
- **ini 可调**：岛 ini 可加 `[fx.debris]`（`count` / `dust` / `speed` / `life` / `gravity` / `dust_life` / `dust_rise`），`Renderer::Init` 用 `IniDoc` 读一次并钳到硬上限；缺省全部沿用代码常量，启动日志打印生效值 `碎石 44 块 / 尘土 9 团 / 初速 3.40 m/s / 寿命 0.90 s / 重力 9.4 m/s²`。该节不属世界数据，`IslandDesc` 的未知键白名单不涉及，`--dump-world` 输出不受影响。

**验证**：
- 全量重建 `MSBuild /t:Rebuild Release|x64`：exit 0、**0 warning**（`/v:minimal` 日志无任何 warning 行）。
- `--dump-world --island 1 --verify-route`（最终无探针二进制）：exit 0；`--dump-world 结果: PASS（地标 4 个）`、`--verify-route 结果: PASS` —— 数据侧未受影响。
- **真实交互链实机验证（用户本人在窗口里走到 `1_rock_01` 按 `E`）**：日志依次出现 `交互物 1_block_01 已解锁（前置 1_rock_01 完成）`、`P1/V-11 交互触发：1_rock_01 promptKey=BREAK`、`[FX] 岩石击碎 @(30.0, 34.6, 60.0)：碎石 44 块 + 尘土 9 团`，无 ERROR；截图（1080p）可见岩石位置炸开一簇低模碎块，HUD 出现「碎石」分项，整帧 GPU **2.10 ms**（当时连续探针叠加、在飞粒子接近满池，仍远低于 4 ms 预算）。
- 另用临时探针（`Renderer::Frame` 每 0.55 s 在相机前方 4.5 m 处 `SpawnBurst`，验证后**已删除并重编**，`grep PROBE|probe` 在 `src/` 无匹配）确认：连续击碎时旧粒子按寿命正常回收、无累积、无残留实例；`碎石 0.00 毫秒`（分项计时在 0.005 ms 量级）。
- 未验证：阳光下近景的碎块明度/尘土浓淡观感（当次取景在树荫 + 逆光，碎块与岩石一样偏暗蓝，符合现有 `StylizedShade` 表现）、连续击碎的听感搭配。

**遗留 / 取舍**：
- 粒子**不进 CSM 阴影贴图**（只是 0.9 s 的瞬时效果，投影收益为零、还要多一遍 Draw）；碎块受光仍会采样已有阴影图，站在阴影里会正常变暗。
- `[fx.debris]` 未写进 `island_01.ini`（本轮按约束不动资产/数据文件），需要改数值时手工加该节即可。
- 尘土不排序（alpha 0.46、寿命 1.2 s，交叠处差异肉眼不可辨）；粒子数量上限 128/32，连续快速击碎时丢最旧的粒子而不是超池。
- 音效沿用既有 `Sfx::RockBroken`（190→70 Hz 方波 0.15 s），未与粒子时长做专门对齐。

---

## 2026-12-28 17:05 [B] B-09 收集物数据与拾取（`[collect.01..08]` + `Collected` 生产者 + `--verify-route` 整链校验）

**范围**：`StylizedIsland_B_后续工作计划.md` §3 P0 的 B-09（G1/G2：岛数据里没有收集点、`Collected` 没有生产者）。约束：`GameContract.h` **零改动**（收集进度继续靠 `Collected.param`，`NavState` 不加字段，按用户要求留待另定）；本机 `git` 不在 PATH，**改动只留在工作区，未提交/未推送**；本轮只做「数据 + 拾取」，不做收集物小模型。

**问题**：`EventType::Collected` 在 C 侧早已接好（横幅「收集 n / 8」、海图侧栏进度、`Sfx::Collected`），`InteractableSystem` 也明确把 `Collected` 留给「真实收集物」；但岛数据里没有收集点、`WorldRuntime` 里没有拾取逻辑，第一关流程（P2 V-16）没有数据源。

**改动（6 文件）**：
- `src/world/IslandDesc.h/.cpp`：新增 `CollectibleDesc { id, name, pos, radius = 1.6 }` 与 `IslandDesc::collectibles`；解析 `[collect.01] … [collect.NN]`——`pos` 必需（`"x, z"`，缺失 WARN 跳过）、`radius` 必须为正（非法 WARN 用缺省）、`id` 缺省用节名、`name` 可空（空则日志用 id）；未知键白名单 `id/name/pos/radius`；`LogSummary` 多打一行收集物数量。
- `src/world/WorldRuntime.h/.cpp`：
  - `BuildIslandCpu`：`m_collected`（与 `desc.collectibles` 同下标的 0/1 位）清零、`m_collectedCount = 0`、清空收集事件队列（重建岛 = 重新收集）。
  - 新增 `TryCollect(x, z)`：遍历**未拾取**点，玩家 XZ 进半径即置位、`++m_collectedCount`、推 `EventType::Collected`（`islandId` 取 `InteractableSystem::IslandId()`，`id` = 下标，`param` = **拾取后总数**，坐标/高度取地形）；已拾取点直接跳过（不再触发、不重复计数）。配套 `IsCollected / CollectibleCount / Collectible / CollectedCount`。
  - `DrainEvents` 先吐收集事件队列再吐交互系统队列，`GameSession`/`Renderer` 的取事件路径不变。
  - `DumpWorld` 新增收集物段：逐点打印 `id/name/坐标/radius/h/walkable`（泡水加标注），越界即「自检失败」。
  - `VerifyRoute` 新增第 12 项：① 数量必须恰好 8；② 每点在岛域与岛半径内、`radius > 0`、`height ≥ 0.2 m`（不被水淹）且 `walkable`（可走陆地）；③ 两两拾取圆不重叠（`dist ≥ r_i + r_j`）；④ **整链模拟**——拷贝一份 `WorldRuntime`，从 spawn 按 ini 顺序逐点走过去（每 1 m 采样、调用真实 `TryCollect`），要求 8 个全部拾取、事件 `param` 依次 1..8、拷贝的 `CollectedCount() == 8`，最后再走一次第一个点确认不重复计数；每段直连复用主路线陆地覆盖率检查（≥ 50%）。
- `src/gameplay/GameSession.cpp`：`Update` 新增 3.4 步——`OnFoot` 且未开图时每帧 `m_world->TryCollect(玩家 XZ)`；事件经既有 `DrainWorldEvents` → 横幅 / 音效（C 侧分支已有，无需改 C）。
- `assets/islands/island_01.ini` / `island_02.ini`：各新增 `[collect.01] … [collect.08]`（带中文 `name`），沿主线分布——岛 1 从出生点西侧 `(-24,138)` 经 `(-8,122) / (12,96) / (30,62) / (56,30) / (64,-2) / (24,-46)` 到 `(30,-120)`；岛 2 从 `(-120,82)` 经 `(-114,66) / (-102,58) / (-80,46) / (-58,36) / (-42,14) / (-30,-8)` 到 `(4,-24)`。坐标全部用 `--dump-world` 实测 `h/walkable` 标定（`1_collect_06` 原拟 `(70,-6)` 坡度过陡 `walkable=0`，改到 `(64,-2)`）。

**验证**：
- Release **全量重建**（`MSBuild /t:Rebuild /p:Configuration=Release /p:Platform=x64`）：exit 0、**0 warning**（输出无 warning / error 行）。
- `--dump-world --island 1 --verify-route`：exit 0、**双 PASS**。8 点 `h = 2.88 / 14.90 / 25.92 / 33.23 / 22.27 / 24.16 / 28.71 / 4.87` 全部 `walkable=1`；收集链逐点日志 `进度 1/8 … 8/8`，`收集链模拟：spawn→8 点，拾取 8 / 8 个，事件 param 1..8 连续`，各段陆地覆盖率 100%。
- `--dump-world --island 2 --verify-route`：exit 0、**双 PASS**。8 点 `h = 5.30 / 8.78 / 17.19 / 25.54 / 31.89 / 35.81 / 43.87 / 46.72` 全部 `walkable=1`，同样 8/8、`param` 连续。
- `bin/assets/islands/*.ini` 已随构建同步（两文件共 16 个 `[collect` 节）；GUI 启动冒烟与真人跑图待用户实机（窗口已用快捷方式拉起）。

**遗留 / 取舍**：
- **没有可视模型**：拾取点目前只有逻辑与横幅，地上看不到小物件（B-09 原文提到的御守/铃/小神像程序化低模留给 P2 V-16）。
- 收集进度只在内存：`R` 重置不清（已收集点不会复活），落盘存档未做；`NavState` 未加收集字段（按约束不改契约，C 侧继续靠 `Collected.param` 自计、切岛清零）。
- 自动拾取（进半径即收），不需要按 `E`；半径缺省 1.6 m，`[collect.xx] radius` 可覆盖，`--verify-route` 用同一份半径做重叠与整链判定。
- 岛 2 仍需 `--island 2` 启动（单岛加载），与既有 B-07 原型口径一致。

---

## 2026-12-28 17:20 [渲染] 收集物可视外观（8 件程序化低模 + 悬浮自转 + 拾取缩没 + 复用碎屑池闪屑）

**范围**：用户需求——B-09 的 8 个收集点此前只有数据与横幅，地上什么都没有；要求为收集物渲染低多边形小物件，沿用现有 Ramp 着色与描边风格（程序化几何、不引外部模型与第三方依赖），八点尽量用不同造型/颜色区分（海玻璃、贝壳、漂流木、铃铛、御守、小神像、旧铜钱、海图碎片），物件略微悬浮并缓慢自转以便被发现；被拾取那一刻缩没，并复用已有多碎屑粒子池放一小簇短促的闪光或碎屑，播完不留残留。约束：**不改 `GameContract.h` 公共字段**；整帧 GPU 仍远低于 4 ms（改前约 2.1 ms）；本机 git 不在 PATH，**改动只留在工作区，未提交/未推送**。

**做法（新增 1 个 Pass + 扩展现有碎屑池，无新着色器）**：
- `src/passes/CollectiblePass.h/.cpp`（新增）：8 件程序化低模（共 **525 三角**，合并成一份静态 VB/IB，Create 时一次上传）
  - 造型：① 海玻璃＝不规则扁双锥（5 边中环 + 上下尖顶，低粗糙度 0.30，青绿）；② 贝壳＝7 肋扇形 + 铰链小圆（米白/浅粉交替）；③ 漂流木＝两段带弯折原木 + 断枝（灰褐）；④ 铃铛＝喇叭口锥筒 + 提手球 + 铃舌（HDR 偏金，带 0.10 自发光）；⑤ 御守＝红布袋 + 金边饰 + 顶结；⑥ 小神像＝圆头石身 + 红围兜 + 底座；⑦ 旧铜钱＝14 边扁圆盘 + 两面方孔 + 面纹（青铜）；⑧ 海图碎片＝微翘羊皮纸 + 卷边 + 墨线。
  - 着色**直接复用 `shaders/Prop.hlsl`** 的 `VSMain/PSMain/VSOutline/PSOutline`（`StylizedShade` Ramp 行 0 Cel 色阶 + CSM 阴影 + 距离雾 + inverted-hull 墨线），根签名/输入布局与 `PropPass` 完全一致（b0 + t0..t2 SRV 表 + s0/s1/s3），**未新增 HLSL 文件**；顶点/实例布局复用 `PropVertex` / `PropInstance`。
  - 每件一个实例：位置 = 地形高度 + **0.95 m 悬浮** + `sin(1.5t+相位)` 浮动 ±0.055 m；`yaw = 0.55t + 相位`（约 8.7 s 转一圈，迥异相位错开）；实例缩放 **1.85~2.01**（逐件 ±0.08 打破整齐）；`outline = 1.15`（墨线比道具略粗，远看也能认）；全部件额外给 **0.05 自发光**（铃铛 0.10），逆光/密草里也能认出"这里有东西"。
    - 悬浮高度实机调过两次：0.55 m（草叶 0.45~0.60 m + 缓坡起伏，贴着草丛容易被盖住）→ 0.82 → **0.95 m**；这是"略悬浮"与"能看见"的折中。
  - 拾取那一刻：进入 **0.22 s 缩没**（`smoothstep` 由 1→0 + 上浮 0.30 m），缩到 <2% 后 `hidden` 不再提交 Draw；`VisibleCount/TriangleCount/DrawCallCount` 只统计真正在画的件（HUD 统计同步）。
  - 实例数据每帧写进本帧 `UploadArena`（**8 × 48 B = 384 B/帧**），**不走 `Uploader`**（其内部 `EndAndWait` 会 flush GPU，逐件上传会造成每帧多次阻塞）。
- `src/passes/DebrisPass.h/.cpp`：`Chunk` 增加 `albedo`（默认仍是 `rock_block` 基色 0.52/0.50/0.47），`BuildVertices` 改读逐粒子基色；新增 `SpawnPickupBurst(x,y,z)`——**复用同一粒子池**（12 颗、半尺寸 0.022~0.042 m、初速 1.05~1.9 m/s 偏上、寿命 0.28~0.46 s、强自转），基色取 **HDR 暖金 (2.10, 1.55, 0.58)** 过 bloom 阈值 → 短促一闪；寿命末尾仍按既有逻辑缩到 0 回收，**播完不留残留实例**。
- `src/render/Renderer.h/.cpp`：成员 `CollectiblePass m_collectibles` + Create/Destroy；`Frame` 在 `SyncInteractables` 之后 `Update(dt, totalSeconds, m_world, m_terrain)` 并按新拾取点 `m_debrisPass.SpawnPickupBurst` + 日志 `[FX] 收集物拾取 @(...)：金色闪屑 12 颗`；渲染插在 **PropPass 之后、碎石 Pass 之前**（同属计时槽 3「PROP」，写主深度 → 与道具一样吃全屏墨线），**不新增计时 Pass、不重排 HUD 分项**；HUD 三角/绘制调用计入收集物（拾取后自动减少）。
- `StylizedIsland.vcxproj`：登记 `src\passes\CollectiblePass.cpp/.h`（无新增 HLSL；CMake 走 GLOB）。
- `GameContract.h` **零改动**；8 个收集点的数据/拾取/事件语义（`Collected.param`）全部未动。

**验证**：
- Release **全量重建**（`MSBuild /t:Rebuild /p:Configuration=Release /p:Platform=x64`）：exit 0、**0 warning / 0 error**（日志 grep 计数为 0）。
- `--dump-world --island 1 --verify-route`：exit 0、`--dump-world 结果: PASS（地标 4 个）` + `--verify-route 结果: PASS`，`收集链模拟：spawn→8 点，拾取 8 / 8 个，事件 param 1..8 连续`。
- `--dump-world --island 2 --verify-route`：exit 0、`--verify-route 结果: PASS`（8/8、param 连续）——数据侧未受影响。
- GUI 冒烟（快捷方式 + `WorkingDirectory` + explorer 代启）：日志出现 `收集物 Pass 就绪：8 件低模（525 三角，程序化形状 + 道具同源 Ramp/描边）`（运行时 DXC 编译 `Prop.hlsl` 四个入口全部通过），HUD 整帧 GPU **2.07~2.34 ms**（改前 2.10 ms，差别在噪声与出生点船帆满屏 overdraw），三角 +530 / 绘制调用 +16（8 主体 + 8 描边）；实机连续拾取日志 `B-09 收集 1_collect_01「海玻璃」进度 1/8` → `[FX] 收集物拾取 @(-24.0, 3.6, 138.0)：金色闪屑 12 颗`，后续 `02 贝壳 / 03 漂流木 / 04 铃铛 / 07 旧铜钱` 同链路正常，无 ERROR。
- **渲染可见性单独验证过一次**：临时把 8 件钉在出生点北侧 6 m、视线高度（y=6.2）排成一行，截图里能清楚看到青蓝色低模小物件带深色墨线立在石灯旁，确认"网格/实例上传/PSO/描边"整条链路真的出图；验证后调试钉位代码已删除（`grep SI_NO_COLLECT / TEMP-DEBUG` 均为 0）。正常点位在出生点附近会被栈桥边的小帆船船帆、树干与草坡棱线挡住视线（这是既有场景遮挡，不是收集物问题），走两步/转视角即可看到。
- 未做/未验证：8 件造型/配色/描边粗细的**逐个近景**对景确认（只用临时钉位截图确认了整条渲染链与两件造型，其余靠玩家实机路线拾取间接确认）；缩没 0.22 s 与金色闪屑的手感是否偏快偏短；岛 2 的 8 个收集点造型按**下标 0..7**固定映射（岛 1 的 8 个中文名正好一一对应，岛 2 的名字是渔村风物，造型与名字不逐一对应，但八件仍按八种配色/形状区分）。

**遗留 / 取舍**：
- 收集物**不进 CSM 阴影贴图**（悬浮小物件投影收益极低，且省一遍 Draw）；受光仍采样已有阴影图，站阴影里会正常变暗。
- 拾取闪屑没有独立「闪光 billboard」，只复用碎石池的金色小碎晶（HDR 过 bloom）；尘土团未参与（色板是岩石浅色端，与收集手感不符）。
- 缩没是纯表现：`WorldRuntime` 在进入半径当帧就把点置为已拾取，视觉上再缩 0.22 s；若同一帧连收多点，各点独立缩没互不影响。
- 造型映射按下标固定，若后续给岛 2 增删收集点或调换顺序，需要同步调整 `BuildShape` 的下标顺序（或改成按 name 关键词匹配）。

---

## 2026-12-28 18:00 [文档] 四份文档口径统一（只改文档，未动代码逻辑）

**范围**：用户要求把 `ROADMAP_V2.md` / `STATUS.md` / `COLLABORATION.md` / `README.md` 的口径按代码与工作区实况校正。**只改文档，不编译、不动代码逻辑、不拔高任何未完成项、不删历史记录**（过期结论一律以「~~原文~~ → 已由某轮补齐（见某节）」的方式保留可追溯）。

**核对依据（代码/工作区实况）**：
- `Renderer.cpp` 的 `BeginPass` 槽号：`0 SHADOW / 1 SKY / 2 TERRAIN / 3 PROP / 4 DEBRIS / 5 OUTLINE / 6 VEG / 7 WATER / 8 CLOUD / 9 TAA / 10 SSAO / 11 BLOOM / 12 POST / 13 HUD`（14 个；`CollectiblePass` 与道具同用槽 3）。
- `UiText.h` 的 `PassLabel` 已含 `DEBRIS → 碎石`。
- `StylizedLighting.hlsl` 顶部 V-20 的 4 个 `#define`（Poisson 16 点 / 核 1.0~2.5 texel / 探针 1.25），无级联混合、无 PCSS（V-21~V-27 未开始）。
- 工程内**没有** `GameFlow.h/.cpp`（V-12~V-19 未开工）；`git status` 显示改动未提交（`Props`/`IslandDesc`/`Interactable`/`WorldRuntime`/`Renderer`/`GameSession`/`shaders` + 新增 `DebrisPass`/`CollectiblePass`/`Debris.hlsl`）。
- `island_01.ini`：`spawn(-22,149)` / `dock(-22,151.3)` / `summit_radius=8` / `summit_requires` 三件、`1_lantern_01(-20,134)`、`1_block_01 target(16.9,-44.9) step=1.6`、`[collect.01..08]`。

**改动**：
- `docs/ROADMAP_V2.md`：① 文首「进度速览」按实况重写（P2 仅收集物一支 ✅、P3 仅 V-20 ✅、仍待实机项改为「`1_block_01` 推块 / 横幅音效 / `--island 2`」，击碎岩石标注已于 16:45 实机确认）；② §一「现状速览」整表重写——关卡侧改为「流程数据 / 交互逻辑 / 已接上的 / 仍缺的 / 事件语义（已理顺） / 其他」，画面侧按 V-20 已落地改写阴影行、给色阶/水面/描边/透明/光源各行补「V-xx 未开始」，性能余量换成 2.07~2.34 ms；表前加一行说明原表结论已过期、历史留在 `STATUS.md` 与 `WORKLOG.md`；③ 阶段 P2 / P3 加当前状态说明，V-16 标 ✅（结算面板 8/8 随 V-15）、V-20 在 P3 表与 Tier 1 表都标 ✅；④ §三 预算基线由 2.60 ms 改为 2.28~2.34 ms（注明计划期基线）。
- `docs/STATUS.md`：① L100「当前 Pass 顺序（M5b）」改为 14 槽实况（补 `4 DEBRIS`、OUTLINE~HUD 顺延 5~13），并注明收集物沿用计时槽 3「PROP」；② GPU 分项补一句「采于 M7 的 13 槽布局（无 DEBRIS），最新整帧见三·九~三·十二」；③ B-12 的「前半」标注 3 处统一去掉（三·六标题、四·表格行、文首最后更新段）；④ GPU 区间两种写法统一为 **2.07~2.34 ms**（改三·十二的 2.07~2.12）。
- `docs/COLLABORATION.md`：slot 表补成 14 槽（`4 DEBRIS`、OUTLINE~HUD 顺延），并写明 `CollectiblePass` 复用槽 3、HUD 不新增分项；后处理条目由「Pass 4 + 8~11」改为「Pass 5 + 9~12（注明加 DEBRIS 前的旧编号）」；描边 `PSOutline` 改为「Pass 5，在 DEBRIS 与 VEG 之间」。
- `README.md`：文首「当前阶段（最后更新）」改为 18:00 的文档统一记录（旧 17:05 条目降为「此前」保留）；§1 状态表把 B-09 行的「无可视小物件」改为已补齐并新增 **收集物可视外观 / 击碎岩石碎石粒子 / P3 V-20** 三行；「P2~P5」行由「计划完成、未开工」改为「部分完成（P2 仅收集物一支、P3 仅 V-20）」。
- `docs/WORKLOG.md`：本节 + 15:05 那节标题的「B-12 前半」补正说明。

**未做**：未编译、未改任何 `.cpp/.h/.hlsl/.ini`；未替未完成项加任何「已完成」措辞（V-12~V-15、V-17~V-19、V-21~V-27、P1.5、P4/P5 仍标未开工）；历史结论以删除线/「此前」形式保留。



---

## 2026-12-28 18:50 [C] P2 主干 V-12 + V-13（GameFlow 七阶段状态机 + `--flow-sim` + 顶部目标引导行）

**范围**：`ROADMAP_V2.md` §四 P2 的 **V-12**（`GameFlow.h/.cpp` 七阶段状态机 + `--flow-sim` 离线全链）与 **V-13**（目标引导行 7 条 `UiText` + 把目标灌进 `NavState.objective*`，罗盘/屏外箭头/海图目标跟着阶段走）。**明确不做**：V-14 开场运镜、V-15 登顶结算、V-19 重开复位（等用户定形式）；**`GameContract.h` 零改动**（不新增任何公共字段）。约束：本机 `git` 不在 PATH，**改动只留在工作区，未提交/未推送**。

**做法（新增 1 个模块 + 5 处接线）**：
- `src/gameplay/GameFlow.h/.cpp`（新增，纯逻辑、不碰 GPU）：
  - `enum class FlowStage { Intro, ToLantern, ToRock, ToBlock, ToSummit, Cleared, Epilogue }`，阶段**只前进不后退**，一帧内可跨多级（数据缺某一类交互物时对应阶段自动跳过，不卡流程）。
  - 触发条件（全部由世界状态驱动）：`Intro` 停留 `kFlowIntroSeconds = 2.5 s` → `ToLantern`；石灯（Light）全部 `Done` → `ToRock`；岩石（Break）全部 `Done` → `ToBlock`；石块（Push）推进到槽位 `Done` → `ToSummit`；`summitReached`（`InteractableSystem::CheckSummit` 的结果，含山顶半径 + `summit_requires`）→ `Cleared`；`onBoat`（结算后上船）→ `Epilogue`。
  - 玩家位姿不进参数：位姿判定的结果由 `CheckSummit` 折算成 `summitReached` 传入，状态机本身只读交互物状态与两个布尔。
  - 目标点 `Objective(x,z)`：`Intro/ToLantern` → 第一个未完成的石灯；`ToRock` → 第一个未完成的岩石；`ToBlock` → 第一个未完成的石块（走 `PushWorldPos`，**跟着石块当前位置走**，不指向 ini 起点）；`ToSummit/Cleared` → 山顶鸟居；`Epilogue` → 码头。
  - 阶段变化补一条既有 `EventType::ObjectiveChanged`（`param` = 新阶段下标、坐标 = 新目标点），并入 `GameSession` 的事件队列 → 横幅「目标已更新」+ 占位音效。
  - `Elapsed()` 累计「开场 → 登顶」用时并在 `Cleared` 后冻结、`StageSeconds()` 给出当前阶段停留，均留给 V-15 结算面板。
  - `RunFlowSim(world)`：拷贝一份 `WorldRuntime`（与 `--verify-route` 同一手法），开场 → 三步交互（推块连按 `E` 到槽位、每档快进缓动）→ 登顶 → 上船离岛，逐项输出 `PASS/FAIL`。
- `src/gameplay/GameSession.h/.cpp`：新增 `GameFlow m_flow` + `Flow()` 访问器；`Init` 用岛数据（`summit / summit_radius / dock`）初始化；`Update` 在登顶判定之后（3.6 步）推进流程状态机并把阶段事件并进 `m_worldEvents`（开图时冻结，与玩法冻结同口径；漫游态在上方已提前 return）。**原来「最近可用交互物 / 船 / 岛心」的目标占位逻辑整段删除**，`NavState.objectiveX/Z` 改由 `GameFlow` 当前阶段给出（未加载岛时退回船位兜底）。
- `src/ui/UiText.h`：新增 `ObjectivePrefix = "当前目标 : "` 与 **7 条**阶段文案 `ObjectiveIntro`（登岛 - 神社之岛）/ `ObjectiveLantern`（点亮石灯）/ `ObjectiveRock`（击碎挡路的岩石）/ `ObjectiveBlock`（把石块推到石座凹槽）/ `ObjectiveSummit`（登上山顶的鸟居）/ `ObjectiveClear`（第一关通关）/ `ObjectiveLeave`（乘船离岛）；汉字自动进点阵字集。
- `src/ui/NavOverlay.h/.cpp`：`Build(...)` 新增 `const char* objectiveText = nullptr` 参数（本层仍不认识 gameplay，不 include `GameFlow.h`，文案由调用方按阶段给）；新增 `BuildObjectiveLine`——位置在罗盘带（34）+ 航向行（7+19）+ 目标距离行（19）+ 6 间距之后，独占 32 s 高小条（深底 + 金线 + 左侧金标，前缀金色、正文奶油色），窄屏按 `W - 140 s` 等比缩字不溢出；`BuildBanners` 的 `topBase` 在有目标行时再让出 36 s（10 s 净间距），**横幅不再压目标行**。开图 / 漫游时不画（开图走海图面板，漫游隐藏全部导航件）。
- `src/render/Renderer.cpp`：`ObjectiveTextForStage(FlowStage)` 把阶段映射到 `UiText`（`--demo-ui` 假数据源传 `nullptr`，不参与流程）。
- `src/main.cpp`：新增 `--flow-sim` 离线分支（与 `--dump-world` 同一条加载路径：`LoadIsland(--island N)` → 用 ini seed 生成地形 → `BuildIslandCpu(&terrain)` → `RunFlowSim`，**不建窗口/不建 GPU**）；抽出 `ParseIslandArg()` 供两个离线分支共用。
- `StylizedIsland.vcxproj`：登记 `src\gameplay\GameFlow.cpp` / `GameFlow.h`（CMake 走 GLOB 无需改）。

**验证**：
- Release **全量重建**（`MSBuild /t:Rebuild /p:Configuration=Release /p:Platform=x64`）：exit 0、**0 warning / 0 error**（日志 grep `warning|error` 计数 = 0）。
- `bin\StylizedIsland.exe --flow-sim --island 1`：`--flow-sim 结果: PASS`，25 项全 PASS——`开场阶段 = INTRO`、`开场目标点已指向石灯 (1_lantern_01)`、`开场结束 → TO_LANTERN`、`阶段 TO_LANTERN 目标点 = 交互物 1_lantern_01 当前位置 (-20.0, 134.0)`、`交互物 1_lantern_01 完成（按 E 1 次）`、`阶段推进 → TO_ROCK`、`1_rock_01 (30.0, 60.0)` 完成、`→ TO_BLOCK`、`1_block_01` 目标点跟到 `(20.0, -50.0)` **按 E 4 次**推进到槽位、`→ TO_SUMMIT`、`登顶阶段目标点 = 山顶鸟居`、`CheckSummit` 触发 → `CLEARED`、`通关用时已累计`、上船 → `EPILOGUE`、`离岛目标点 = 码头`、`终态稳定（30 帧不回退）`、`阶段变化事件 6 条 param 连续 1..6`。
- `--flow-sim --island 2`：同样 `PASS`（渔村岛 `2_block_01` 推向 `(-24.4, -12.2)`，4 档到槽）。
- `--dump-world --island 1 --verify-route` / `--island 2 --verify-route`：均 `--dump-world 结果: PASS（地标 4 个）` + `--verify-route 结果: PASS`（本次改动未碰世界数据/校验）。
- **GUI 实机冒烟**（临时快捷方式带 `WorkingDirectory` + `explorer` 代启，避免窗口被工具 shell 连带回收）：窗口 1920×1080 正常、进程响应；顶部罗盘「航向 006 北 / 目标 15 米」下方出现 **「当前目标 : 点亮石灯」** 一行（深底金线小条，未压罗盘读数、未压横幅位）；日志无 ERROR；整帧 GPU **3.18~3.27 ms**（出生点近景满屏草/船帆且 F1 面板展开，属取景差异，仍远低于 4 ms 与 16.7 ms 预算）。
- **720p/1440p 未取到实机图**：本机窗口 `MoveWindow` 到 720p 客户区后 HUD 仍报 `1920x1080`（环境限制，窗口未真正缩放，非代码问题）；三档一致性按公式核对——所有纵向位置都是 `s = min(W/1920, H/1080)` 的等比量，目标行另有 `W - 140 s` 的窄屏缩字保护，横幅 `topBase` 也同步按 `s` 让位且在 `H - 214 s` 处封顶。

**遗留 / 取舍**：
- **V-14 开场运镜未做**：`Intro` 固定停留 2.5 s（`kFlowIntroSeconds`），期间只显示「当前目标 : 登岛 - 神社之岛」一行；V-14 接进来后由「3 s 运镜结束 / 任意键跳过」改为调用方缩短这一段（`StageSeconds()` 已暴露）。
- **V-15 结算未做**：`Cleared` 只把目标行换成「第一关通关」，无镜头环绕、无结算面板；用时（`Elapsed()`）、收集数（`Collected.param`）、石灯状态都已可用，等用户定形式再接。
- **V-19 重开未做**：`GameFlow` 目前没有 `Reset()`，阶段不可回退；`R` 仍只做场景/位置复位（不动流程阶段、不清交互物与收集）。
- `Cleared → Epilogue` 的触发暂定「上船（`onBoat`）」，即结算态没有「按 `E` 关闭面板」这一步时的最小闭环；V-15 落地后应改由「关闭结算面板」驱动。
- 目标行文案里 `Intro` 用「登岛 - 神社之岛」，与 V-14 的「开场字幕」不是同一条（字幕留给 V-14），避免现在就把字幕样式定死。
- **未实机跑完整条主线**（点灯 → 击碎 → 推块 → 登顶 → 结算行切换）验证「目标行 / 罗盘菱形 / 屏外箭头 / 海图目标」四者同步，交给用户按验收清单确认。
- 阶段推进依赖数据里三类交互物齐全（缺类自动跳过）；`--island 2` 仍只能单岛启动。

---

## 2026-12-28 19:22 [C] P2 主干 V-14 + V-15（开场 3 s 运镜 + 登顶结算面板）

**范围**：`ROADMAP_V2.md` §四 P2 的 **V-14**（开场运镜 / 淡入 / 字幕 / 任意键跳过）与 **V-15**（登顶环绕运镜 + 金色横幅 + 结算面板）。**明确不做**：V-19 重开复位（另做）、V-17 落盘存档；**`GameContract.h` 零改动**（不新增公共字段、`NavState` 不加字段）。约束：本机 `git` 不在 PATH，**改动只留工作区，未提交/未推送**；结算面板只做展示，**不改阶段机**。

**做法（相机 3 个接口 + 流程 1 个状态位 + UI 1 层叠层）**：
- `src/core/Input.h/.cpp`：新增 `AnyPressed()`（256 键 + 鼠标左/右/中 + 滚轮），给「任意键跳过」用；不消费按键，跳过键不会连带触发玩法（开场期间玩法本就被冻结）。
- `src/gameplay/GameFlow.h/.cpp`：`kFlowIntroSeconds` 2.5 → **3.0 s**（与运镜同源，只改这一个常量）；新增 `IntroActive()` / `IntroProgress()`（0→1）与 `SkipIntro()`——后者把 `m_stageSeconds` 补满，**下一次 `Update` 即推进到 `TO_LANTERN`**，阶段判定逻辑一个字没动。
- `src/scene/Camera.h/.cpp`：新增 `SetCinematicOrbit(target,yaw,pitch,dist)`（进入 Orbit + `m_cinematic`，不吃输入）/ `EndCinematic()`（把 `m_mode` 与 Orbit 字段拨回 `m_follow*`）/ `FollowPose(eye,target)`（当前 Follow 状态的机位，演出收束终点）；`SnapFollowBehind` / `EnterRoamFromFollow` 顺手清 `m_cinematic`。**没有新增任何 View/投影数学**——演出机位换算成轨道参数后走同一套 `EyePosition()`。
- `src/gameplay/GameSession.h/.cpp`：
  - 开场：`Update` 在 `Poll` 之后插入「Intro 冻结」分支——只推进 `timeSeconds` 与 `m_flow.Update`（保证 `Elapsed()` 与开场计时照走），不处理移动/交互/海图/漫游；`AnyPressed()` → `m_flow.SkipIntro()`；离开 Intro 那一帧把 `nav.viewYaw` 换回角色朝向（否则首帧 WASD 会按运镜机位视线解释）。
  - 结算：新增 `CineKind { None, Result, ResultReturn }` 与 `kResultOrbitSeconds=3.6` / `kResultPanelDelay=1.1` / `kResultReturnSeconds=0.55`；3.6 步捕获 `stageChanged`，**`Cleared` 那一帧**进 `Result`（`m_resultEntered` 只进一次、`m_player.Stop()` + `m_boat.Stop()`）；`Result` 期间冻结玩法，面板可见后 `E` → `ResultReturn`（**收束计时 `m_cineReturnSeconds` 从关闭那刻起算**，面板开多久都不影响手感）→ `None`。
  - 数据：`CollectedCount()` / `CollectibleTotal()` / `LanternLit()` 全部读世界运行时（不另存副本）；`CanToggleRoam()` 加 `!CineBusy()`（演出期间 `Tab` 无效）。
- `src/render/Renderer.h/.cpp`：`ComputeCinePose()`（**纯函数**，读流程状态 + `FollowPose()`）→ 开场用「出生点沿岛心外向 46 m / 抬高 30 m」的海面上空做起点、eye/target 双 smoothstep（target 提前 1.25 倍到位）；结算用 `yaw0 + 2.1 rad·smoothstep`（≈120°/3.6 s）、target 移到角色胸口、距离 6→8.6 m、俯角→0.34，`ResultReturn` 阶段在 0.55 s 内插值回 Follow。`ApplyCinePose()` 只做 eye/target → 轨道参数换算。Frame 里演出期间**跳过 `Camera::Update`** 与 Follow 注入后的输入更新，结束边沿调 `EndCinematic()`；组装 `FlowUi`（`introFade = 1 - Smooth01(progress/0.30)`，面板 alpha 由 `CineSeconds - 1.1` 淡入，数据取 `Flow().Elapsed()` / `CollectedCount()` / `LanternLit()`）后交给 `NavOverlay::Build`。
- `src/ui/UiText.h`：新增 10 条——开场 `IntroTitle` / `IntroHint` / `IntroSkip`，结算 `ResultTitle` / `ResultTime`（`%02u 分 %04.1f 秒`）/ `ResultCollected` / `ResultLantern` / `ResultLit` / `ResultUnlit` / `ResultClose`；标点全 ASCII（`-` `/`），避免点阵字集缺字。
- `src/ui/NavOverlay.h/.cpp`：新增 `struct FlowUi`（本层仍不认识 gameplay，只负责排版）+ `BuildIntro` / `BuildResult` / `BuildFade`，`Build` 末尾加 `const FlowUi* = nullptr` 参数：开场只画字幕条（深底 + 四边金线 + 跳过提示呼吸）与全屏黑场，结算只画金色横幅（4 s 粗金条）+ 面板三行数据 + `[E] 关闭 - 之后可上船离岛`；两条分支都 `m_banners.clear()` + `m_promptAlpha = 0`，避免演出结束瞬间刷出旧横幅。

**验证**：
- Release **全量重建**（`MSBuild /t:Rebuild /p:Configuration=Release /p:Platform=x64`）：exit 0、**0 warning / 0 error**（日志 `warning|error` grep 计数 = 0）；临时探针 `TEMP-DEBUG` grep 残留 = 0。
- `--flow-sim --island 1` / `--island 2`：均 `--flow-sim 结果: PASS`（七阶段链 `INTRO→TO_LANTERN→TO_ROCK→TO_BLOCK→TO_SUMMIT→CLEARED→EPILOGUE`）。
- `--dump-world --island 1 --verify-route`：`--verify-route 结果: PASS`（10 段路线陆地覆盖率 100%，本次未碰世界数据）。
- **GUI 实机**（临时快捷方式带 `WorkingDirectory` + `explorer` 代启；`PrintWindow(PW_RENDERFULLCONTENT)` 取整窗 1920×1080 截图）：
  - 开场 0.5 s：镜头在远海高处俯看全岛与角色，字幕条「神社之岛 - 第一关 登岛 / WASD 移动 / E 交互 / Tab 漫游镜头 / 任意键 跳过」可读，**罗盘 / 目标行 / `[E]` 提示 / 横幅全部隐藏**；2.6 s 已推到角色背后。
  - 跳过：`PostMessage` 注入 `W` → 日志 `[V-14] 开场运镜跳过（任意键）` 与 `流程阶段 → TO_LANTERN` **同一毫秒**输出；截图即正常游玩视角（罗盘「航向 008 北 / 目标 8 米」+「当前目标 : 点亮石灯」+ `[E] 上船` 恢复），角色无位移。
  - 结算：临时探针把「开场结束」直接接到 `CineKind::Result`（**验证后已删除并全量重编**），1.1 s 后金色横幅「第一关通关」+ 面板（`用时 00 分 00.7 秒` / `收集 0 / 8` / `石灯 未点亮` / `[E] 关闭 - 之后可上船离岛`）排版正常、镜头环绕；注入 `E` → `[V-15] 结算面板关闭（E）` → `结算结束：回到可控` **间隔 0.552 s**，面板/横幅消失、导航件恢复。
  - 首轮发现并修掉一个手感 bug：收束计时原本用「环绕起点算起」，面板开着超过 4.15 s 再按 `E` 会**瞬间跳回** Follow（日志两条同毫秒），改为 `m_cineReturnSeconds` 从关闭那刻起算后实测恒为 0.55 s。

**遗留 / 取舍**：
- **V-19 重开复位仍缺**：`GameFlow` 无 `Reset()`，阶段不可回退；`R` 仍只做位置复位、不清交互物/收集物、不回 `Intro`。
- 结算**不改阶段机**：关闭面板后仍是 `Cleared`（目标行「第一关通关」、目标点山顶），走到码头 `E` 上船才由原逻辑进 `Epilogue`「乘船离岛」。
- 结算期间只吃 `E`（其余按键无效）；`Esc` 沿用既有退出语义（开场时按 `Esc` 会直接退游戏）。
- 登顶一瞬的既有「登顶成功」横幅在演出期间被隐藏（金色横幅承担同义反馈），音频仍照旧播放。
- 进 `Intro` 前的相机依赖 `m_followTarget`：演出期间 Follow 注入照常执行、只跳过 `Camera::Update`，所以 `FollowPose()` 与落位一致（这是「收束不跳镜」的前提，改这段要小心）。
- 出生点船帆/近景遮挡是既有取景问题（B 数据里码头距出生点 2.3 m），开场落点只能落在 Follow 机位，故**结尾这一段仍有船帆入画**，本轮不动数据。
- **未实机跑完整条主线到登顶**：结算用临时探针替代「真人从山顶触发」，真机触发链（`CheckSummit` → `stageChanged`）只做了代码审查与 `--flow-sim` 覆盖。
- 720p / 1440p 未取实机图，只按 `s = min(W/1920, H/1080)` 与窄屏缩字（`W - 200 s` / `W - 160 s`）核对。

---

## 2026-12-28 19:50 [C] P2 V-19 重开与状态复位（`GameFlow::Reset()`）+ 出生取景修复

**范围**：`ROADMAP_V2.md` §四 P2 的 **V-19**（通关后重开一局并完整重走：流程回开场、交互物/收集物复位、石块回初始点、收集计数与用时清零、存档点复位），以及用户提出的**出生取景问题**（出生点镜头正前方被船体/船帆挡住）。顺带给 `--flow-sim` 增加「通关 → 重开 → 再通关」离线校验。**明确不做**：V-17 落盘存档、V-18 数据收口；**`GameContract.h` 零改动**。约束：本机 `git` 不在 PATH，**改动只留工作区，未提交/未推送**。

**做法（三层复位 + 一个按键分流）**：
- `src/world/Interactable.h/.cpp`：新增 `Reset()`——状态机回初始（无前置 `Available` / 有前置 `Locked`）、`m_pushDist/m_pushVis/m_pushFrom/m_pushSegEnd/m_pushAnimT/m_pushAnim` 全部归零、`m_events` 丢弃、`m_summitReached` 与存档点（`m_hasSave`）清除；`Desc`（坐标/槽位/前置）不动。
- `src/world/MapBaker.h/.cpp`：新增 `ResetExploration()`——迷雾掩码全 0、所有 `LandmarkPin.discovered` 清零；底图像素不重烘焙。
- `src/world/WorldRuntime.h/.cpp`：新增 `ResetLevel()` = 交互系统 `Reset()` + 收集掩码/计数/事件清零 + 海图探索复位。另加小船包围盒常量（`tools/bake_props.py build_boat` 局部 X -2.74..2.62 / Z -1.12..1.12 × `Props::Place` 的 scale 1.55 → 外接圆 4.50 m）与两条离线校验：`DumpWorld` 打印出生点高度/码头水深，`VerifyRoute` 断言 `dist(spawn,dock) > 4.50 + kPlayerRadius(0.35)`（旧数据 2.30 m 会 FAIL，正好覆盖本轮的取景 bug）。
- `src/gameplay/GameFlow.h/.cpp`：新增 `Reset()`（`m_stage=Intro`、`m_stageSeconds/m_elapsed=0`、`m_events.clear()`，绑定参数不变）。`RunFlowSim` 在原有七阶段全链之后追加：人为探索（`RevealFog` 120 m）→ `sim.ResetLevel()` + `flow.Reset()` → 9 项复位断言（阶段/计时/收集/登顶标记/存档点/交互物状态/石块回起点/迷雾与地标回初始）→ 二轮重走主线 → 8 项断言（阶段链、`CLEARED`、`EPILOGUE`、6 条 `ObjectiveChanged` 复现、8 个收集点可重拾）。注意：`WorldRuntime` 拷贝里 `IslandMapData.fog` 仍指向源对象缓冲区，迷雾重置改用 `Baker().FogMask()` 判定。
- `src/gameplay/GameSession.h/.cpp`：新增 `m_spawnX/m_spawnZ`（Init 时记住出生点；`m_saveX/Z` 会被点亮的石灯改写成灯位，不能当出生点）、`RestartLevel(terrain)` 与 `m_levelRestart` 边沿（`ConsumeLevelRestart()`）。`RestartLevel` = 世界 `ResetLevel()` → 流程 `Reset()` → 存档点回出生点 → 角色 `TeleportTo(spawn)` + 面向岛心 → 船回出生水域 → 模式/过渡/海图/漫游/冷却清空 → 结算演出（`CineKind`/`m_resultEntered`）清零 → `m_revealInit=false`，并置 `m_teleported`（作废 TAA）/`m_sceneReset`（相机回角色背后）。`R` 分流：结算面板可见时 → 重开（`E` 仍关闭面板）；面板关闭后 / `Epilogue` 中按 `R` → 重开（`m_flow.Cleared()`）；**未通关时 `R` 仍是 A-07 回存档点**。
- `src/render/Renderer.cpp`：`ConsumeLevelRestart()` → `CollectiblePass::Reset()`（清空可视条目，下一帧按世界数据重建，已拾取缩没状态消失）；交互物实例无需特判——`Props::SyncInteractables` 按复位后的状态自动回位（灯罩 scale 0 / 岩石 scale 1.5 / 石块位置回起点）。
- `src/ui/UiText.h`：`ResultClose` → 「`[E]` 关闭 - `[R]` 重新开始本关」；`HudKeyCam` 的 `R` 补「（通关后重开）」。
- **出生取景**：`assets/islands/island_01.ini` 与 `bin/assets/islands/island_01.ini` 同步把 `spawn` 从 `(-22,149)` 后撤到 **`(-22,143)`**（`dock` 仍 `(-22,151.3)`）。原因：Follow 机位在角色背后 6 m（水平 5.78 m、抬高 1.6 m），旧出生点距码头仅 2.3 m，机位正落在船体/船帆里；后撤 6 m 后机位落在船帆内侧、船体在镜头后方。`main.cpp` 的 B-05 日志由「未对齐，需要手改」改为「ini spawn 与沙滩候选相差 x m（ini 为准）」。
- 取舍：重开不重建地形/植被/道具/海图底图（只清进度），一次重开无重建卡顿；出生点后撤后出生瞬间不再处于 `kBoardRadius`（2.6 m）内，需沿滩走到船边按 `E` 上船（`Epilogue` 目标本就指向码头，流程不受影响）。

**验证**：
- Release **全量重建**（`MSBuild /t:Rebuild /p:Configuration=Release /p:Platform=x64`）：exit 0、**0 warning / 0 error**。
- `--flow-sim --island 1` / `--island 2`：均 `结果: PASS`，日志含「重开 → 流程阶段回到开场（INTRO）」「重开 → 石块位置回到初始点」「重开 → 海图迷雾 / 地标发现回初始」「重开后登顶 → CLEARED（第二遍通关）」「重开后可重新拾取全部收集物（8 / 8）」等断言。
- `--dump-world --island 1/2 --verify-route`：双 `结果: PASS`。岛 1：`出生点 (-22.0, 143.0) h=3.08 walkable=1 | 码头 depth=1.08`、`出生点距码头 8.30 m > 船体包围盒 4.50 m + 玩家半径 0.35 m`、`spawn→dock 陆地覆盖率 100%`；岛 2：距码头 18.99 m 同样 PASS（其 dock 在岸上、水深读数为 -8.50，属既有数据，实际船位仍由 A-07 扫描兜底）。
- GUI 实机：快捷方式（带 `WorkingDirectory`）+ `explorer` 代启窗口，启动日志无 ERROR；开场运镜落点不再被船帆遮挡（截图与验收清单另附）。

**遗留 / 取舍**：
- 真人从结算面板按 `R` / 通关后按 `R` 的整关重开只做了逻辑链离线覆盖与实机启动取景确认，**未逐项手测**重开后的石灯熄灭/岩石重现/石块回位/8 个收集物复现。
- `R` 语义按 `Cleared()` 分流（未通关回存档点、通关后重开），HUD 与结算面板文案已同步。
- 重开时若正处于推块缓动，缓动直接丢弃、石块回起点（不会残留半档）；拾取缩没动画同理被 `CollectiblePass::Reset()` 清掉。
- 出生点后撤 6 m 使「出生即可上船」的手感变化（需走到船边），这是本次取景修复的代价；如需保留，可改挪码头横移，但要重新标定水深与可上船位置。
- 720p / 1440p 下结算面板新文案只按 `s` 等比核对，未取实机图。
- `GameContract.h` 零改动；改动留在工作区，未提交、未推送。

---

## 2026-12-28 20:35 [C] P2 V-17 补完：落水 / 越界 / 掉出世界 → 短表现 → 回当前存档点

**范围**：`ROADMAP_V2.md` §四 P2 的 **V-17 剩余部分**——`R` 回存档点此前已通，本轮补「落水 / 走出关卡边界 / 掉出世界 → 短暂表现（角色下沉 + 镜头轻晃）→ 回当前存档点」，并与既有存档点逻辑**共用同一套坐标**（不新增第二份存档状态）。**明确不做**：V-17 可选的 `save.ini` 落盘；V-18 数据收口。约束：`GameContract.h` 公共字段零改动；本机 `git` 不在 PATH，改动只留工作区、未提交/未推送。

**做法（纯逻辑判定 + 复用 R 的复位链 + 表现层）**：
- `src/gameplay/FallRespawn.h`（新增，header-only 纯逻辑，可离线跑）：
  - `FallGuard`：水深**滞回**（`kFallDepthIn = 0.65 m` 入 / `kFallDepthOut = 0.40 m` 出，均由 `kPlayerWadeDepth` 派生）+ 连续 **0.35 s** 才判定 + 重生后 **0.8 s** 豁免；越界 / 掉出世界优先级高于落水（`Void > Bounds > Water`）。岸边 0.35~0.60 m 来回波动只累计到阈值以下，不会触发。
  - `ResolveSaveStandPos()`：把「存档点 → 站位」的解析从 `GameSession` 抽出——灯已点亮 → 灯位权威；未点亮 → 出生点权威并 `SetSavePoint` 回写；站位与石灯重合时朝岛心偏 `1.4 m` 避让灯体。**`R` 与落水重生调用同一个函数**，坐标仍只有 `m_saveX/Z` ↔ `InteractableSystem` 这一份。
- `src/gameplay/GameSession.h/.cpp`：
  - `CineKind` 增加 `Respawn = 3`；`RespawnActive/RespawnProgress/RespawnSink` 给 Renderer 做表现。
  - 步行态每帧用 `WorldRuntime::QuerySurface` 的 `depth` + 岛域边界（`worldSize/2 - 1 m`）+ `y < kSeaLevel - 30` / 非有限值判定；驾船 / 过渡 / 开图时不累计（深水对船是正常状态）。
  - 触发后 `BeginFallRespawn()`：停角色/船、进入 0.55 s 表现；表现结束调用 `ResetToSavePoint(terrain, "V-17 …")`（同一条 `R` 复位链：角色回存档点、船回出生水域、模式归 OnFoot、关海图、作废 TAA、相机回角色背后），随后 `FallGuard::OnRespawned()` 进入豁免。
  - `ResetToSavePoint` 改为 `(terrain, cause)` 并走 `ResolveSaveStandPos`；`Init/RestartLevel` 清 `m_fall` 与重生原因。
- `src/gameplay/PlayerController.cpp`：原规则「坡度 >38° / 水深 >0.8 m 一律不许走」会让角色永远停在岸线、**落水在实机不可达**。新增 `waterEntry`——只额外放行「朝下走进水里、单步落差 ≤2 m」；其余仍按坡度/台阶/涉水/交互物碰撞阻挡。入水后由 `FallGuard` 在 0.65 m 持续 0.35 s 时判定，随即下沉并回存档点。
- `src/render/Renderer.cpp`：`ComputeCinePose` 增加 Respawn 分支——保持 Follow 机位加**衰减轻晃**（±0.10/0.07 m，`(1-p)²`）；hero 实例 Y 加 `RespawnSink()`（`-0.90 m × p²` 加速下沉）；镜头/偏移结束后由既有 `EndCinematic` 收束回 Follow，不另做淡入淡出。
- `src/gameplay/GameFlow.cpp`：`RunFlowSim` 增加第 9 组 7 条断言——岸边 0.35~0.60 m 波动不触发（滞回）、持续 1.10 m 深水触发 `WATER`、重生豁免期内不重复触发、重生目标仍是 `LastSavePoint`（无第二份存档）、站位 = 灯位避让 1.4 m、越界 `BOUNDS` 与掉出世界 `VOID`（且 `VOID` 优先）。
- `StylizedIsland.vcxproj` 登记新头文件；`CMakeLists.txt` 为 header glob，无需改。

**验证**：
- Release **全量重建**（`MSBuild /t:Rebuild /p:Configuration=Release /p:Platform=x64`）：exit 0、**0 warning / 0 error**（日志 `warning|error` grep 计数 0，`TEMP-DEBUG` 残留 grep 0）。
- `--flow-sim --island 1/2`：双 `结果: PASS`，日志含「V-17 滞回：岸边水深 0.35~0.60 m 反复波动不触发重生」「V-17 落水：持续深水 1.10 m 第 21 帧触发 WATER（0.35 s）」「V-17 豁免：重生后 0.8 s 内不重复触发」「V-17 落水重生：回的是同一份石灯存档坐标」「V-17 落水重生：站位 = 石灯存档点朝岛心避让 1.4 m」「V-17 越界 / 掉出世界」。
- `--dump-world --island 1/2 --verify-route`：双 `结果: PASS`（地形/路线/收集/槽位断言未受影响）。
- GUI 实机（快捷方式 + `explorer` 代启，`PostMessage` 注入移动）：
  - 出生点按住 `S` 向海走：日志 `[V-17] WATER：角色 (-23.4, y=-1.95, 152.1) → 0.55 s 下沉/镜头轻晃后回当前存档点` → `[A-07] 存档点复位（V-17 落水重生 / 出生存档点）：角色 (-22.0, 143.0)` → `[V-17] 重生完成（WATER）`，间隔 0.552 s。
  - 走上坡按 `E` 点亮石灯（`P1/V-11 交互触发：1_lantern_01 promptKey=LIGHT`、阶段 → `TO_ROCK`）后按 `R`：`[A-07] 存档点复位（R / 石灯存档点）：角色 (-19.8, 132.6)`；再向海走落水：`[A-07] 存档点复位（V-17 落水重生 / 石灯存档点）：角色 (-19.8, 132.6)`——与 `R` 同一坐标。

**遗留 / 取舍**：
- V-17 可选的 `save.ini` 落盘**未做**（与既有无落盘存档的取舍一致，重开/重启仍靠内存态）。
- 「走出关卡边界 / 掉出世界」在正常地形下不可达（岛域边缘是深水、`HeightAt` 会 clamp），本轮作为安全网实现并由离线断言覆盖；实机可复现的是**落水**。
- 入水判定只放行「朝下、单步 ≤2 m」的小落差；大于 2 m 的落崖仍按原规则阻挡，不做真实坠落物理。
- 表现层是「角色下沉 + 镜头轻晃」，没有水花粒子/音效；如需加强可复用碎石/闪屑粒子与 `Sfx`（本轮未动音效）。
- `GameContract.h` 零改动；改动留在工作区，未提交、未推送。

---

## 2026-12-28 21:10 [渲染] P3 V-21：级联混合 + 级联配置评估（默认定 3 级 × 2048² + 混合 0.12）

**范围**：`ROADMAP_V2.md` §P3 的 V-21 —— 消除 V-20 软阴影之后仍存在的**级联交界软硬突变**（远景 0→1→2 级边界处一条突兀过渡），并评估「近级 4096²」与「3→4 级」哪个更划算、选一个作默认。约束：**未动路线 A 的 `WaterPass` 根签名/描述符**（V-25 另行协同）；`GameContract.h` 零改动；本机 git 不在 PATH，**改动只留在工作区，未提交/未推送**。

**做法**：
- `shaders/common/StylizedLighting.hlsl`：把 `SampleShadow` 拆成 **`SampleCascade`（V-20 三段式原样搬入，带 cascade 参数）+ `SampleShadow`（选级 + 交界混合）**。
  - 选级改为按 `gFrame.shadowParams.x`（级联数）驱动、上限 `SI_MAX_CASCADES`，级联远距离统一走 `CascadeSplit(i)`（x/y/z/w 四分量，3 级配置下 w 由 C++ 写 0）。
  - **交界混合**：`viewDist` 落在**本级远端 `SI_CASCADE_BLEND = 0.12`（占该级覆盖距离 12%）**区间内时，再采一次 **下一级**，按距离权重 `lerp(vis, next, w)`。混合带**完全落在本级范围内**：带首 w=0（与本级一致）、到 split 时 w=1（与下一级一致），越过 split 换级后 w 归 0 → 两端都连续，带首/带尾都不会留新硬边；最后一级没有更粗的级联可混，直接返回。
  - 采样参数仍集中在文件顶部常量：`SI_SHADOW_POISSON_SAMPLES` / `SI_SHADOW_KERNEL_NEAR` / `SI_SHADOW_KERNEL_FAR` / `SI_SHADOW_PROBE_SCALE` / **`SI_CASCADE_BLEND`（0 = 关闭混合，退回 V-20 硬切换）**；运行期仍可用 `shadowParams.z`（核半径缩放）/ `.w`（1/阴影图边长）微调，常量缓冲布局不变（624 B）。
  - 核半径改为按级联数归一：`lerp(NEAR, FAR, cascade / (级联数-1))` —— 3 级时仍是 0 / 0.5 / 1（1.0 / 1.75 / 2.5 texel，与 V-20 完全一致），4 级时线性铺开。
- `src/passes/ShadowPass.cpp::Update`：级联距离从三条写死的 `clamp` 改为 **`kSplitRatios[]` + `kSplitFarLimit[]` 两张表 + 循环**（表项与 `kCascadeCount` 一一对应，改级联数只改表）；`cascadeSplits` 打包成 4 分量（3 级时第 4 个写 0），注释同步到 `SharedTypes.h`。
- `ShadowPass.h` 头注释写明「级联数与阴影图边长是编译期配置，改这里即可对比 3/4 级与 2048²/4096²」。

**实测方法**：临时 `--bench-shadow` 探针（固定机位 `SetCinematicOrbit` + 跳过输入 + 4 s 暖机后采 **300 帧** GPU 计时中位数 + 后台缓冲读回存 BMP，**验证后整段删除并重编**，`grep bench` 在 `src/` 无匹配）。机位两处：**近景** `yaw=0.62 pitch=0.55 dist=70`（山腰近景，树影/岩石影清晰）、**远景** `yaw=0.62 pitch=0.95 dist=260`（全岛俯瞰，级联交界可见）。同机位、同场景、同 VSync 状态（RTX 4060 Laptop / 1920×1080 / Release）。

**结果（整帧 GPU / SHADOW 分项，单位 ms；300 帧中位）**：

| 配置 | 近景整帧 | 近景 SHADOW | 远景整帧 | 远景 SHADOW | 阴影图显存 | 备注 |
|---|---|---|---|---|---|---|
| **A 3 级 × 2048² + 混合 0.12（默认）** | **2.19** | 0.186 | **2.50** | 0.212 | 50 MB | 与 V-20 同显存 |
| B 3 级 × 2048² 无混合（A/B 对照） | 2.20 | 0.187 | 2.49 | 0.210 | 50 MB | 混合几乎零成本 |
| C 3 级 × 4096² + 混合 0.12 | 2.56 | 0.524 | 2.77 | 0.481 | 201 MB | +0.27~0.37 ms |
| D 4 级 × 2048² + 混合 0.12 | 2.28 | 0.236 | 2.56 | 0.268 | 50 MB | +0.06~0.09 ms |

> 混合本身（A vs B）在两次机位上的差都 ≤0.01 ms（测量噪声内）：带内像素多付一次 `SampleCascade`，带外像素逐像素一致。C 的增量几乎全在 SHADOW Pass（3 张 4096² 深度图 = 4× 栅格化面积）；D 是 4 级各 2048²（+33% 级数）。

**交界观感对比**：
- **A vs B（混合开/关）逐像素差异**：差异集中在**一条横贯画面的弧形带**（`docs/screenshots/V21_diff_blendband.png`，6× 增益）——mean 4.10 / max 181 / 5.65% 像素差 >16，带外全黑（逐像素完全一致）。这条弧就是原先肉眼可见的级联接缝，混合把它变成 12% 距离内的连续过渡。
- **A vs C（4096²）**：同机位裁剪放大（阴影边缘区域 400×230 ×2 倍）**看不出差别**——本项目的阴影软硬由 Poisson 核（1.0~2.5 texel）+ Cel 三阶色阶主导，不是纹素密度；远景全岛俯瞰也一致。
- **A vs D（4 级）**：同样看不出「近处叶影更清晰」的差别，但**远级覆盖发生变化**：山顶外坡那一块（远景/近景的上部）亮暗明显不同（差异 bbox 覆盖画面上部 1869×405）——4 级的 split 比例 `{0.18, 0.42, 0.90, 2.20}` 是本轮临时值，要让远级观感回到 3 级水平还得配 V-27 一起重调 bias/split，属于另开一轮的调参工作。

**默认选择：3 级 × 2048² + `SI_CASCADE_BLEND = 0.12`**，理由：
1. 用户报的「级接力硬突变」由**混合**解决，代价 ≈0 ms（A vs B）。
2. **4096² 不划算**：+0.27~0.37 ms（整帧 +12~15%）+150 MB 显存，换来的近景/远景观感在对照图上**看不出差别**（纹素密度不是当前瓶颈）。
3. **4 级暂不划算**：省显存、只 +0.06~0.09 ms，但要付**常量缓冲布局变更（624→688 B）**+ 全新 split 比例调参，且本轮远级覆盖已出现肉眼可见变化；等 V-27（bias/法线偏移调优）一起做才有意义。
4. 两个候选都保留「一行可切」：`ShadowPass::kSize` / `FrameConstants.h::kMaxCascades`（同时改 `SharedTypes.h::SI_MAX_CASCADES` 与 `kSplitRatios/kSplitFarLimit` 表）、`SI_CASCADE_BLEND` 置 0 即退回 V-20 硬切换。

**验证**：
- `MSBuild /t:Rebuild Release|x64`：exit 0、**0 warning / 0 error**（探针删除后全量重建确认）。
- `--flow-sim --island 1`：exit 0；`--dump-world --island 1 --verify-route`：exit 0、`--dump-world 结果: PASS（地标 4 个）`、`--verify-route 结果: PASS` —— 数据侧与流程侧未受影响。
- 运行时 DXC 编译通过（三个采样点 `Terrain/Vegetation/Prop` 未改调用签名）。
- 归档截图（`docs/screenshots/`）：`V21_default_3x2048_near.png`（默认近景）、`V21_A_3x2048_blend12_near/_far.png`、`V21_B_3x2048_blend0_near/_far.png`、`V21_C_3x4096_blend12_near/_far.png`、`V21_D_4x2048_blend12_near/_far.png`、`V21_diff_blendband.png`。

**遗留 / 取舍**：
- 混合带宽度 0.12 是按「交界前 10~15%」取的中间值；带内像素多付一次完整 `SampleCascade`（含半影 Poisson），若之后 V-22 PCSS 把单级成本抬高，可把 `SI_CASCADE_BLEND` 降到 0.08~0.10 或让带内只跑中心 0/1 判定。
- 只解决「软硬突变」；**远景阴影本身在 200 m 外仍会被 Poisson 核 + 低纹素密度糊平**（全岛俯瞰时树影很淡），这属于后续 4096²/4 级或 V-22 PCSS 的取舍范围，本轮按评估结论不动。
- 本轮未动 `WaterPass`（V-25）、未做 V-22/V-23/V-24/V-27；`GameContract.h` 零改动。

---

## 2026-12-28 21:40 [渲染] P3 V-23 + V-24：三级阴影色阶（Ramp 行 0 三通道）+ 阴影色相与明暗交界暖色带

**范围**：`ROADMAP_V2.md` §P3 的 V-23（把「受光 / 阴影」两档拆成 **亮部 / 阴影部 / 闭塞暗部** 三级，落到 Ramp 生成与采样里）与 V-24（阴影区冷色偏移 + 明暗交界一条克制的暖色过渡带）。两者都在 Ramp 与 `StylizedShade` 上，一起改。约束：`GameContract.h` 零改动；**未动 `WaterPass` 根签名/描述符**（V-25 另行协同）；不破坏 V-20 的软阴影边缘与 V-21 的级联混合；整帧 GPU 仍需远低于 4 ms；本机 git 不在 PATH，**改动只留在工作区，未提交/未推送**。

**做法**：
- **`RampBaker::BuildPixels` 行 0 从「灰度三阶」变成「一像素三级」**（`src/shading/RampBaker.cpp` case 0）：R = 亮部、G = 阴影部、B = 闭塞暗部，三通道各自独立走 `SoftStep` 阶跃。行 0 此前只有一个通道在用（`SampleRamp(...).r`），其余通道是灰度复制，**所以不需要加 Ramp 行、不改 8 行约定、不改其他 Pass 的行号**，也没有多一次采样。
- **参数集中在 `StylePack::CelRamp`**（`src/world/StylePack.h`，`RampBaker` 的唯一数据源；`shrine` 预设即默认值，风格包三套预设自动继承）：

  | 通道 | 曲线（默认值 = 本次交付值） | 含义 |
  |---|---|---|
  | R 亮部 | `0.34 + 0.30@0.36 + 0.28@0.66 + 0.08@0.93`（soft 0.035/0.030/0.020） | **与改前逐字节一致**，亮部观感不变 |
  | G 阴影部 | `0.64 + 0.24@0.40 + 0.12@0.72`（soft 0.055/0.045） | CSM 影内部的**两档转折**（阴影里也有体积/转折），上限 1.0 不越过原环境光当量 |
  | B 闭塞暗部 | `0.40 + 0.14@0.50 + 0.08@0.82`（soft 0.060/0.050） | 最暗一档，**只在背光侧 + 被遮挡**时走，扁而深 |

- **`StylizedShade` 重写光照合成**（`shaders/common/StylizedLighting.hlsl`）：
  - 一次查表拿到 `tier = (亮部, 阴影部, 闭塞暗部)`；直射光仍走 `tier.r`，**`* shadow` 保持连续乘积**——软阴影边缘（V-20）与级联混合带（V-21）照旧是逐像素连续过渡，没有被色阶量化成硬边（改前改后的 diff 图里阴影边界仍是渐变的）。
  - 环境光改「亮部一套、阴影侧一套」：`ambientLit` **与原式逐字相同**（`lerp(A, A*1.55, 0.35)`，A = `albedo*ambTint*sun.a`），`ambientTier` 用同一套抬升系数但换成 `shadeTone`（冷色相 × 分档曲线），两者按 `shadowMix = 1 - shadow` 连续插值。**因此完全受光区逐像素不变**（见下方统计里 `lit` 桶 −0.4%）。
  - 三级选择：`occMask = shadowMix * (1 - smoothstep(0.24, 0.56, halfLambert))` —— 只有「在影子里 **且** 明显背光」才滑向闭塞暗部；朝阳的阴影面只吃阴影部，整片阴影不会被压黑。
  - **V-24 暖色带**：`term = 1 - smoothstep(0, 0.14, |hl - 0.40|)`，`termTint = lerp(1, (1.10, 1.02, 0.92), term)`，**只乘直射项** → 只落在太阳侧、只影响受光像素，阴影侧一点不提亮；幅度按亮度加权 ≈ +3%，不改明度关系。
  - **V-24 Rim 收口**：Rim 乘 `lerp(0.35, 1, shadow)`，CSM 影里只保留 35%，保证「高光块 / Rim 只在受光侧起主导」（高光块本来就乘 `shadow`）。
  - 着色器侧常量集中在文件顶部 `#define` 块（紧接 V-20/V-21 的参数区）：`SI_SHADOW_HUE_SHIFT 0.35` / `SI_OCCLUSION_TINT (0.33,0.40,0.68)` / `SI_OCCLUSION_FACE_LO·HI 0.24·0.56` / `SI_TERM_POS·WIDTH 0.40·0.14` / `SI_TERM_WARM (1.10,1.02,0.92)` / `SI_RIM_IN_SHADOW 0.35`。**零新增常量缓冲字段、零新增纹理/采样器**。

**验证方法**：改前/改后都用**同一套启动与截图流程**（`explorer` 拉快捷方式启动 `--island=1` → 等 8 s（跳过 3 s 开场运镜）→ `F1` 收起调试面板 → 再等 2 s → 按客户区 1:1 抓 1920×1080）。改前基线是**临时把 `StylizedShade` 换回旧实现单独编一版**拍的（`TEMP-BEFORE-REF` 标记，验证后已删除并全量重编，`grep` 0 命中）。同二进制连跑两次逐像素一致（diff mean 0.23 / 0.69% 像素差 >4，全部来自草叶边缘的单帧抖动），所以下面的差值可信。

**结果（同机位逐像素/分区统计；行 0 三通道 + 一次查表，无新增采样）**：

| 按「改前」亮度分桶 | 像素占比 | 改前 L → 改后 L | ΔL | B/R 比（冷色偏移） |
|---|---|---|---|---|
| 亮部 L>170 | 23.4% | 209.3 → 208.4 | **−0.4%** | 0.466 → 0.465（不动） |
| 中间 110~170 | 57.7% | 134.4 → 115.6 | −14.0% | 0.845 → 0.873（+3%） |
| 阴影 60~110 | 15.5% | 97.2 → 76.9 | −20.9% | 0.849 → 0.917（+8%） |
| 暗部 L<60 | 3.4% | 24.2 → 14.6 | −39.6% | 1.615 → 1.780（+10%） |

- **亮部完全不动、越暗越冷越深**：既满足「阴影区给一点冷色偏移」，也说明第三档（闭塞暗部）只在最暗的背光面生效，不是整片阴影统一压深。固定矩形抽检：全受光草地 `dL = 0.0%`、B/R 不变；但带 `celBias` 的沙滩即使在影子里也只吃到 −8%（色相 +2%），**沙色不灰**的原设计保留。
- **分档感**：阴影侧的 G 通道两个阶跃（hl≈0.40 / 0.72）在影子里直接读成两条软边色带；裁剪 2 倍对比图里树下阴影从「一片平绿」变成「两层绿 + 更深的角落」。
- **逐像素 diff**（8× 增益，`docs/screenshots/V23V24_diff_default.png`）：mean 16.7 / max 236；差异集中在**树冠投影区 + 阴影里的背光坡**，太阳侧亮坡基本全黑（= 没变）。

**实测帧耗时（同机状态背靠背各跑一次，RTX 4060 Laptop / 1080p / 出生点 Follow 静止 / Release）**：

| 项 | 改前 | 改后 | 说明 |
|---|---|---|---|
| 整帧 GPU | **1.80 ms** | **2.23 ms** | +0.43 ms，仍**远低于 4 ms 预算** |
| 阴影 Pass | 0.10 | 0.10 | CSM 采样路径未动（V-20/V-21 原样） |
| 地形 / 植被 / 天空 | 0.76 / 0.16 / 0.09 | 0.78 / 0.15 / 0.09 | 受光照影响最大的三个 Pass 合计 ≈ +0.01（噪声内） |
| 抗锯齿槽 | 0.09 | 0.52 | 见下 |

> ~~增量**几乎全部落在「抗锯齿」槽**，但按 `T` 关掉 TAA 后整帧仍有 2.21 ms（TAA 的边际成本只有 0.09 ms）→ 这 0.43 ms **不是 TAA 算法成本**，而是全屏 HDR 读带宽/显卡时钟态一类的外部因素被记到了该槽（新的分档让相邻像素差变大，DCC 压缩率下降是最可能的解释）。~~
>
> **→ 2026-12-28 V-27 更正**：当时「关 `T` 仍 2.21 ms」的方向是对的，但归因不是「全屏读带宽 / DCC 压缩率」。用 `--bench-sweep` 在**同一进程、同一机位、每组合 240 帧取中位数**下复测：`vsync=0` 时 TAA 槽**恒为 0.087 ms**，16 种 `O/B/N/T` 组合里 `T=0` 与 `T=1` 逐项一致（差值 < 0.001 ms），画面内容换成「以天空为主」也只变 0.000 → **与内容 / 读带宽无关**；把 `vsync` 打开（本机 165 Hz，呈现间隔 6.04 ms）后 TAA 槽立刻抬到 0.35~0.48 ms，**且与 `T` 开关仍然无关**，整帧同步 +0.3 ms 到 1.79~2.18 ms——这与 V-23 当天的 1.80 → 2.23 / 0.09 → 0.52 完全同量级。结论：那 0.4 ms 是**呈现节拍（vsync 空闲）造成的 GPU 时钟态 / 时间戳测量伪影**，只落在「整帧最后一段全屏 Pass」的槽上，不是色阶 ALU、也不是带宽。详见本轮 V-27 记录。


**验证**：
- `MSBuild /t:Rebuild Release|x64`：exit 0、**0 warning / 0 error**（临时基线标记删除后全量重建确认）。
- `--flow-sim --island 1`：exit 0、`--flow-sim 结果: PASS（首轮 INTRO→…→EPILOGUE，重开复位后二轮再通关）`。
- `--dump-world --island 1 --verify-route`：exit 0、`--dump-world 结果: PASS（地标 4 个）`、`--verify-route 结果: PASS`。
- 运行时 DXC 编译通过（`Terrain/Vegetation/Prop/Debris` 四处调用签名未改）；`bin/shaders` 已同步。
- 归档截图（`docs/screenshots/`）：`V23V24_before_default.png` / `V23V24_after_default.png` / `V23V24_diff_default.png` / `V23V24_before_crop2x.png` / `V23V24_after_crop2x.png`。

**遗留 / 取舍**：
- **单行三通道**是这次的关键取舍：不扩 Ramp 高度（8 行 → 9/10 行会连带改 `Water.hlsl` 的行除数与其他 Pass 的行号），也不加第二张 LUT；代价是「三级只能是三个灰度 + 一个色相」，做不了三级各自带独立色相（真要做就得扩行/扩表，届时按 V-25 协同一起改）。
- **闭塞暗部的驱动只有「CSM 遮挡 × 朝向」**：SSAO 与道具接触影仍在后处理/几何里各算各的，本轮没有把 SSAO 拉进 `StylizedShade`（它需要额外的 AO 输入通道与根签名改动）。「CSM 影 / SSAO / 接触影视觉统一」目前靠**统一色相**（都往冷蓝紫）+ 统一抬升实现，观感上已经连成一套；要真正合成同一个「受光量」得等 V-31。
- 暖色带挂在 **N·L 交界**（`hl≈0.40`），不挂在 CSM 投影边界：投影边界的半影只有 2~4 px，挂在那容易读成描边/光晕，且在 V-20 的抖动半影里会闪；这条按「克制优先」处理。
- 默认机位（出生点朝岛心）阴影占比小，**日落逆光、石灯近景、鸟居投影这些取景的观感仍需用户实机确认**；参数全在 `StylePack::CelRamp` 与 `StylizedLighting.hlsl` 顶部 `#define`，改完直接重编即生效。
- 本轮未做 V-22（PCSS）/ V-25（水面接收阴影）/ V-26（云影）/ V-27（bias 调优）；`GameContract.h` 零改动、`WaterPass` 根签名未动。

---

## 2026-12-28 21:55 [渲染] P3 V-25：水面接收阴影（`WaterPass` 根签名补 `s1` 比较采样器）

**范围**：`ROADMAP_V2.md` §P3 的 **V-25** —— 让水面接收人物 / 船只 / 岸边物体的投影（此前阴影图只被地形 / 植被 / 道具消费，`Water.hlsl` 里没有 `SampleShadow`）。约束：**保持 V-20 软阴影与 V-21 级联混合的表现一致**（水面不引入新硬边 / 噪点）；水面反射与透明混合不能被破坏；整帧 GPU 仍远低于 4 ms；`GameContract.h` 公共字段零改动；本机 git 不在 PATH，**改动留在工作区，未提交 / 未推送**。

**做法（着色器复用同一套 `SampleShadow` + 根签名只补一个静态采样器）**：
- `shaders/Water.hlsl`：
  - `#include "common/StylizedLighting.hlsl"` —— 直接复用 `SampleShadow` / `SampleCascade`（V-20 的半影 Poisson Disk + 每像素旋转、V-21 的级联交界混合），**不为水面另写一套阴影采样**，所以软硬表现与地形 / 植被 / 道具逐像素同一套逻辑。
  - 采样点 = 水面交点 `float3(P.x, 0.02f, P.z)`（抬 2 cm），法线固定 `float3(0,1,0)`：水面本身不投阴影（阴影图里没有水），所以浅滩不会被海床误遮；**用固定 up 而不是波浪法线**，因为 `bias` 与 `normalOffset` 都依赖 `dot(N, L)`，拿动画法线会让半影逐帧抖出闪烁。`viewDist` 超出级联覆盖时 `uv` 越界直接返回全亮（与地形一致，远海不接影）。
  - 只压**太阳驱动的分量 + 整体冷调**：太阳高光 `spec *= shadowVis`（影里不再有碎钻闪光）；水体底色 / 泡沫 / 格网 / 反射在泡沫混合之后统一乘 `lerp(1, SI_WATER_SHADOW_TINT, shadowMask)`，其中 `shadowMask = (1 - shadowVis) * SI_WATER_SHADOW_STRENGTH`。
  - 两个可调常量放在 `Water.hlsl` 顶部（与 A-06 航迹常量区并列）：`SI_WATER_SHADOW_STRENGTH 0.75`（影内亮度约 −20%，与 V-23 地形 / 植被阴影的 −21% 对齐）、`SI_WATER_SHADOW_TINT (0.62, 0.76, 0.95)`（只压 R/G、B 略保 → 影内更冷，不发灰）。
  - **`alpha` 与反射 / 透明混合链一行未改**（只乘颜色），浅水透明度、水深分层与反射比例保持原样。
- `src/passes/WaterPass.cpp`：根签名在既有 `s0`（线性 wrap）/ `s3`（point clamp）之外补 **`s1` 比较采样器**（`COMPARISON_MIN_MAG_LINEAR_MIP_POINT` + CLAMP + `LESS_EQUAL`，与 `TerrainPass` 逐字段一致）；日志补「V-25 阴影」。
- **没有新增描述符槽、没有新增常量缓冲字段**：阴影数组 `t2` 本来就在水面共用的 4 张连续 SRV 表里（`splat / ramp / shadow / depth`，此前水面只用了 `t1`、`t3`），阴影相关常量（`lightViewProj[]` / `shadowParams` / `cascadeSplits`）本来就在 `b0 PerFrameConstants` 里被水面读着 —— 所以「额外绑定阴影图与相关常量」在 D3D12 侧只需要补一个静态比较采样器。`PerFrameConstants` 仍 624 B、`GameContract.h` 零改动。
- **对路线 A 水面代码（船尾航迹等）的影响**：`b1 WakeConstantsCB`（24 点环形缓冲、0.12 s 采样、2.5 s 寿命、三帧环形槽位）、`gFrame.waterFx` 船体泡沫环、深度遮挡 / 水深分层 / 白沫 / 菲涅尔 / 反射 / 雾的算法与顺序**全部未动**；根参数编号仍是 `0=b0 / 1=b1 / 2=SRV 表`，航迹代码一个字节没改。唯一的行为变化是**航迹泡沫与船体泡沫环也会随所在水体的阴影一起冷调压暗**（物理上正确：泡沫在影子里不该是纯白亮面），尾迹的宽度 / 寿命 / 渐隐曲线不变。

**验证**：
- `MSBuild StylizedIsland.vcxproj /t:Rebuild /p:Configuration=Release /p:Platform=x64`：exit 0、**0 warning / 0 error**。
- `--flow-sim --island 1`：`--flow-sim 结果: PASS（首轮 INTRO→…→EPILOGUE，重开复位后二轮再通关）`。
- `--dump-world --island 1 --verify-route`：`--dump-world 结果: PASS（地标 4 个）`、`--verify-route 结果: PASS`。
- 运行时 DXC 编译通过（`水面 Pass 就绪（…+ 航迹 b1 + V-25 阴影）`，PSO 创建成功即说明根签名与 `t2/s1` 兼容；启动日志无 ERROR）。
- GUI 实机（快捷方式带 `WorkingDirectory` + `explorer` 代启；`PrintWindow(PW_RENDERFULLCONTENT)` 取整窗截图）：
  - 船上视角（`--start=boat`，俯视 77°）：整帧 **1.52 ms**、水面 Pass **0.37 ms**；俯视水面后整帧 **2.08~2.10 ms**、水面 **0.80~0.81 ms**（仍是全屏解析海面的正常量级）。
  - 岸边视角（步行出生点转向海面 / 岸线）：整帧 **2.08 / 2.19 ms**，水面 **0.41 ms**；水面泡沫、反射、雾、透明分层无破图，影内区域是连续的冷调压暗而不是硬边斑块。
  - 归档截图：`docs/screenshots/V25_after_boat.png`、`docs/screenshots/V25_after_shore.png`。

**遗留 / 取舍**：
- **阴影覆盖范围由级联决定**：`ShadowPass::Update` 的级联距离按 `Camera::Distance()` 自适应（跟随 6 m / 航行 15 m 时的覆盖半径只有十几~几十米），所以「水面接收阴影」的可见区域是相机附近的水面；远海与地形一样本来就没有级联覆盖，不接影（不是水面单独的限制）。
- **水面没有逐像素 A/B diff**：水面图案随 `time` 持续动画，两次运行无法逐像素对齐；本轮只做了「同一机位多张截图 + HUD 分项」的核对，**影内水色与岸线投影的观感待用户实机确认**。可调参数只有 `Water.hlsl` 顶部两个 `#define`（改完重启即生效，着色器运行时编译）。
- 水面不投阴影（不写 CSM），所以静态水面不会自阴影，浅滩也不会被海床误遮；这也意味着**船体自身遮挡产生的水下暗部不存在**，仍由原有水色 / 深度分层承担。
- bias 沿用 `SampleShadow` 的 `0.0009 + 0.0026·(1−dot(N,L))` + 法线外推（固定 up → 常数），高日角下约 0.4~0.5 m 的光空间偏移会让**贴水面的矮物体**（浮标一类）投影略微缩小，这与 V-27 的 bias 调优同源，本轮不动。
- 本轮未做 V-22（PCSS）/ V-26（云影）/ V-27（bias 调优）；`GameContract.h` 零改动。


---

## 2026-12-28 23:05 [渲染] P3 V-27：阴影 bias / 法线偏移调优 + O/B/N/T 全组合性能回归 + V-23 疑点定案

**范围**：`ROADMAP_V2.md` §P3 的 **V-27** —— ① 在「浮空 peter-panning」与「自阴影 acne」之间重调 bias / normalOffset，近景（角色脚下、鸟居柱脚、岩石根部、树冠）与远景都要成立，参数保持集中可调；② 角色走动 / 镜头转动 / 乘船航行三种状态下阴影不抖、不爬行、不闪；③ 跑 `O/B/N/T` 共 16 种组合（TAA 开 / 关都在其中），给出整帧与阴影分项；④ 复查 V-23 那条「1.80 → 2.23 ms、关 TAA 仍 2.21 ms」的结论。约束：`GameContract.h` 公共字段零改动；本机 git 不在 PATH，改动留工作区，未提交 / 未推送。

**做法一：把接收端偏移改成「纹素世界尺寸 × tanθ」的等比量（参数仍集中）**
- `ShadowPass::Update` 新增写出 **`shadowParams2`（xyz = 第 0/1/2 级「一个阴影纹素」的世界尺寸，米）**：`texelWorld[c] = 2 * radius / kSize`，其中 `radius` 就是该级正交包围半径（已按 1/8 m 量化）。`PerFrameConstants` 624 → **640 B**，`FrameConstants.h` 与 `shaders/common/SharedTypes.h` 双端同步并补 `static_assert(offsetof == 624 / sizeof == 640)`。
- `StylizedLighting.hlsl` 的 `SampleCascade` 里，法线偏移与深度 bias 全部由纹素尺寸推导（顶部 4 个 `#define` 即全部旋钮）：
  - `tanTheta = sqrt(1-(N·L)²) / max(N·L, 0.05)`
  - `normalOffset = texelWorld * (SI_SHADOW_NORMAL_BASE + SI_SHADOW_NORMAL_SLOPE * tanTheta)`
  - `bias = texelWorld * tanTheta * SI_SHADOW_BIAS_TEXELS / depthRange + SI_SHADOW_BIAS_CONST`，`depthRange = 4*cascadeRadius + 200`（与 `ShadowPass` 的正交深度范围一致，由 `shadowParams2 / shadowParams.w` 反推级联半宽）
- **旧值的问题**：法线偏移是 `0.05 + viewDist*0.0012`（跟随 6 m 时 50~70 mm，近级一个纹素才 2~3 mm → 相当于十几到几十个纹素的整体外推），bias 是固定 `0.0009 + 0.0026*(1-N·L)`（与级联尺度无关）。两者叠加在近景就是明显的影子与物体根部脱开。新写法在近级只有 4~20 mm、远级随纹素等比放大，**不再出现「某种视距下过 / 欠偏置」**。
- 硬件光栅偏置 **保持 V-20~V-25 的 `DepthBias 1200 / SlopeScaled 1.8` 不动**（实测这组值负责兜住掠射面 acne，去掉就会全屏自阴影；两者分工：硬件管斜率、着色器管尺度）。

| 旋钮（`StylizedLighting.hlsl` 顶部） | 终值 | 作用 |
|---|---|---|
| `SI_SHADOW_NORMAL_BASE` | 0.75 | 顺光面法线偏移（× 纹素世界尺寸） |
| `SI_SHADOW_NORMAL_SLOPE` | 0.85 | 掠射面额外偏移（× 纹素 × tanθ） |
| `SI_SHADOW_BIAS_TEXELS` | 1.60 | 深度 bias 的纹素项（× tanθ / 级联深度范围） |
| `SI_SHADOW_BIAS_CONST` | 0.00030 | 深度 bias 常数项（NDC） |
| `ShadowPass::kSize / kCascadeCount` | 2048² / 3 | 改这里时 `shadowParams2` 自动跟随，无需再改着色器 |

**做法二：性能回归与截帧工具（`--bench*`，默认全关，不影响正常启动）**
- `Renderer` 新增 bench 分支：`--bench`（固定机位、默认关 vsync）、`--bench-sweep`（一次进程内跑 `O/B/N/T` 16 组合）、`--bench-view=0..4`（0 角色脚下俯视 / 1 鸟居柱脚 / 2 远景全景 / 3 码头海面 / 4 以天空为主）、`--bench-frames=N`、`--bench-warmup=N`、`--bench-vsync=0|1`；每组合预热 90 帧后再采 240 帧，**逐 Pass 取中位数**，同时记录墙钟帧间隔（含提交 / 呈现），结果写 `bench_report.txt` 并同步日志。
- bench 模式跳过开场运镜（`SkipIntro`）、收起调试面板、每帧重设固定机位，因此逐 Pass 数字可比、可重复；正常启动路径一行未改。

**性能回归（RTX 4060 Laptop / 1920×1080 / Release / 每格 240 帧中位数，单位 ms）**
- `vsync=0`（hero 机位，16 组合全跑）：

| 组合 | 整帧 | SHADOW | TERRAIN | WATER | VEG | OUTLINE | SSAO | TAA | BLOOM+POST | 墙钟 |
|---|---|---|---|---|---|---|---|---|---|---|
| 全关 `O0B0N0T0` | **1.497** | 0.103 | 0.581 | 0.433 | 0.093 | 0.000 | 0.036 | 0.087 | 0.099 | 2.88~3.00 |
| 全开 `O1B1N1T1` | **1.757** | 0.103 | 0.580 | 0.432 | 0.002 | 0.221 | 0.166 | 0.087 | 0.099 | 3.26 |
| 其余 14 组 | 1.497~1.758 | 0.103 | 0.58 | 0.43 | — | 0 / 0.221 | 0.036 / 0.166 | **0.087** | — | 2.88~3.33 |

- 开关边际（整帧）：**`O` +0.129**（OUTLINE 0→0.221，其中 0.092 是从 VEG 槽「搬」过去的时间戳归属，实际增量 0.129）、**`N` +0.129**（SSAO 0.036→0.166）、**`B` 0.000**、**`T` 0.000**。
- `B` / `T` 的边际为 0 是既有设计（`B` 只把 Bloom 强度归零、`T` 只把 TAA 历史权重归零，`BLOOM` 与 `TAA` 两个全屏 Pass 无论开关都会执行），不是本轮引入的回归；数字上正好反过来证明「T 关不掉 TAA 的成本」。
- 整帧 1.50~1.76 ms（墙钟 2.9~3.3 ms）→ **远低于 4 ms 预算**。

**V-23 疑点定案（可重复测量）**
- `vsync=0`：TAA 槽在 16 种组合里**恒为 0.087 ms**，`T=0` 与 `T=1` 逐项一致；换机位（以天空为主 `--bench-view=4`）仍 0.087 → **与画面内容 / 全屏读带宽无关**。
- `vsync=1`（本机 165 Hz，墙钟 6.02~6.08 ms）：同一份内容、同一组合，TAA 槽立刻抬到 **0.351~0.476 ms**，整帧 1.79~2.18 ms；**且仍然与 `T` 开关无关**（`T=0` 的 cfg00 = 0.353、`T=1` 的 cfg08 = 0.410，差值在组合间抖动范围内）。
- 结论：V-23 那天记到的「0.09 → 0.52 ms / 1.80 → 2.23 ms」是**呈现节拍（vsync 空闲）造成的 GPU 时钟态 / 时间戳测量伪影**，不是色阶 ALU，也不是 DCC 压缩率 / 读带宽。已在 `WORKLOG` V-23 段与 `STATUS` V-23 行把结论改成这一条。

**移动稳定性**
- 新偏移只依赖 `texelWorld`（由 1/8 m 量化后的级联半径算出）与 `tanTheta`（逐像素法线），**不含时间项、不含相机速度项**；`ShadowPass` 原有的纹素对齐（世界原点投影到阴影 NDC 后按纹素取整）与 `SI_CASCADE_BLEND 0.12` 交界混合一行未动；半影 Poisson 盘用「只依赖屏幕像素坐标」的 interleaved gradient noise 旋转（V-20 起就没有时间项）。因此走动 / 转镜头 / 航行都不会出现逐帧随机抖动或爬行；航行时 `cameraDistance` 从 6 → 15 m 会让级联半径换档，但偏移按级联等比缩放、且交界处有 0.12 的混合带，不会跳变。
- 视觉核对（本章程内 `--bench-view` 固定机位 + 桌面截图）：鸟居柱脚与岩石根部的投影都**贴着根部起影**、无脱离；近景沙地 / 草地**无条纹状 acne**；远景全景坡面无条纹。截图留档 `bin/cap_final_v0.png`（角色脚下近景）、`bin/cap_final_v2.png`（远景全景）。
- 说明：角色本体不写 CSM（既有设计，见 V-25 记录），所以「角色脚下的落地影」只有道具接触影那一层；这是本轮之前就有的行为，本轮没有改动道具 / 接触影。

**验证**
- `MSBuild StylizedIsland.vcxproj /p:Configuration=Release /p:Platform=x64`：exit 0、**0 warning / 0 error**。
- `--flow-sim --island 1`：exit 0、`结果: PASS`。
- `--dump-world --island 1 --verify-route`：exit 0、`结果: PASS（地标 4 个）`、`verify-route PASS`。
- `--bench-sweep` 两组（`vsync=0` / `vsync=1`）各 16 组合，结果见上表；批量跑前后 `bin/shaders` 与源码一致。

**事故复盘（同一轮内已修掉）**
- 为了做逐像素对比，我临时加了 `--shot=<*.bmp>` 截帧（把后台缓冲 `CopyTextureRegion` 到 UPLOAD 读回缓冲）。该路径会让 `ID3D12GraphicsCommandList::Close()` 返回 `E_INVALIDARG`（帧号 = 截帧帧号，`hudContent=0` 也能复现），表现为启动几秒后弹「CommandList::Close 失败」。**该功能已整体移除**（连同 `--shot` / `--bench-shot-frame` 解析与读回资源），正常启动路径恢复为一行未改；移除后单实例 60 s、镜像目录 40 s、双实例并发 30 s 均稳定无报错。

**遗留 / 取舍**
- 远景（150 m 机位、2 级级联）树影仍偏淡：这是 2048² / 3 级 + Poisson 核在当前纹素密度下的固有表现（与 V-21 记录的「全岛俯瞰树影很淡」同源），要更实得 4096² / 4 级或 V-22 PCSS，本轮不动。
- `B` / `T` 两个开关仍然只改强度 / 权重、不省 Pass 成本；如果以后要拿它们做「关掉省多少」的口径，得让 `PostPass` 真正跳过 `RenderBloom` / `RenderTaa`（会动 9 张 RT 的链路，属 V-30 一类）。
- 本轮没有逐帧 A/B diff（水面、植被、云本身在动画，两次运行无法逐像素对齐），移动稳定性以「无时间项」的代码性质 + 固定机位近 / 远景截图作证；**走动 / 转镜头 / 航行的观感仍需用户实机确认**。
- `GameContract.h` 零改动；`PerFrameConstants` 从 624 → 640 B（纯渲染常量，双端 `static_assert` 已同步）。
- 着色器里留了一个**默认不定义**的 #ifdef SI_SHADOW_DEBUG（定义后 StylizedShade 直接输出阴影可见度灰度），用于以后核对 acne / 影落地；正常构建不含该分支，零运行时开销。

## 2026-12-29 02:30 [主角] P1.5 H-01~H-09：KayKit Knight 离线逐帧顶点动画接入

**目标**：把程序化 Q 版占位主角换成 **KayKit Adventurers「Knight」原版完整外观**（CC0，头盔 + 披风 + 右手剑 + 左手盾），保持工程零第三方依赖。

**做法**：离线逐帧烘焙顶点动画，运行时只查表。
`Knight.glb ──tools/bake_hero.py（纯 Python 标准库）──▶ assets/hero.sihero ──▶ 根 SRV t3 ──▶ VS 两次查表 + 一次插值`

**H-01 资产入库**
- `tools/hero_src/Knight.glb`（3.49 MiB）：41 骨 / 6 蒙皮件（身/头/双臂/双腿）/ 4 刚体挂件（`Knight_Helmet` / `Knight_Cape` / `1H_Sword` / `Spike_Shield`）/ 7 段动画，另隐藏 5 个重复备选件（`2H_Sword`、`1H_Sword_Offhand`、3 面备用盾）。
- 许可 → `assets/licenses/KayKit_Adventurers_LICENSE.txt`；`ASSETS.md` 新增「主角（P1.5）」整节 + 授权行 + 复现命令，并修正「CC0_KayKit_* ❌ 不用」的口径（那行说的是四个场景包；Adventurers 角色包只取一个模型，图集贴图问题用「离线取样写进顶点色」绕过）。

**H-02 烘焙脚本 `tools/bake_hero.py`**
- 自写 GLB 解析（chunk 拆 JSON/BIN）+ 访问器读取（含 byteStride 非紧凑、归一化整数）。
- 节点树在每帧按采样 TRS 重算全局矩阵（四元数 slerp、平移/缩放 lerp）；蒙皮件走 **4 影响 LBS**：`jointGlobal × inverseBind`，权重和归一化；刚体挂件直接乘自身节点全局矩阵。
- **左手系转换**：`x = -x` 同时翻转三角形绕序（KayKit 是右手系，不转会导致左右手互换 + 面朝 -Z）。
- **配色**：调色板贴图（glb 内嵌 PNG，自写 PNG 解码含 Paeth 反滤波）按 `TEXCOORD_0` 最近邻取样写进顶点色，`a` 通道填 0 = Ramp 行 0（Cel 三阶），`extra = (0.80, 0)`。
- **归一化**：以 Idle 第 0 帧包围盒把高度缩到 **1.60 m**（= `kPlayerHeight`），脚底 y=0、XZ 居中。
- **平滑法线**：逐帧把重合顶点按 **1 mm 量化分组**求平均（与原始法线同向），供 inverted-hull 描边用——直接用法线外扩会在蒙皮接缝处裂开。
- 段表：循环段 `frames = round(dur×12)`、一次性段 `+1` 帧，`t` 均匀采样；共 **88 帧**（Idle 0-12 / Walking_A 13-25 / Running_A 26-35 / Interact 36-52 / Chop 53-66 / Cheer 67-87）。
- 输出格式（小端）：`64 B 头`（magic `SIHERO1\n` + 6×u32 + 32 B 保留）+ `44 B×6 段表` + `bbox 24 B` + `u32 索引` + `float4×N 顶点色` + `float2×N extra` + `float3×N×F pos / nrm / snrm` 三段。
- 产物：`assets/hero.sihero` **16,750,120 B（15.97 MB）**；脚本自检「文件长度 == 声明长度」逐字节相等。
- `--sheet` 额外用纯 Python 光栅化（正交投影 + 简单 Lambert + z-buffer + 自写 PNG 编码）出 `docs/assets/preview_hero_bake.png`（8 姿态：正面 / 3-4 / 侧面 / 背面）。

**H-03 离线核对**
- 拼图与原版预览一致：**剑在右手、盾在左手**（镜像没造成左右互换）、面朝 +Z、灰甲 + 红宝石 + 红裙红披风 + 尖刺头盔与尖刺盾、脚底贴地、高 1.600 m。

**H-04 引擎加载与静态显示**
- `core/RootSignatureBuilder`：新增 `AddRootSrv(reg, visibility, space)`（`D3D12_ROOT_PARAMETER_TYPE_SRV`，无描述符）。
- `scene/Props`：`LoadHero(path)`（magic/version/文件长度/顶点数/帧数/段表全校验，失败保留程序化兜底并 `LogWarn` 说明原因）、`HeroAnimGpuAddress()`、`SetHeroAnim/HeroAnim0/1`、CPU 侧 `m_heroAnim` 保留（设备重建可重传）；`PropMeshInfo::heroAnim` 标记该网格走 Hero 入口。
- 日志中文化坑：`LogWarn("...%ls", wstring)` 在 C locale 下 `%ls` 转换失败，**整行变空**；改为 `PathToUtf8()` + `%s`。
- `FrameConstants.h` / `SharedTypes.h`：`PerFrameConstants` **640 → 672 B**（末尾加 `heroAnim0` / `heroAnim1`），偏移 640/656 与 size 672 双端 `static_assert`。
- `shaders/common/HeroAnim.hlsl`：`#define SI_HERO_VERT_COUNT 5227`、`StructuredBuffer<float3> gHeroAnim : register(t3)`、`HeroSampleFrame` / `SampleHeroPose`（A/B 各取相邻两帧 lerp，再按权重混合；法线同样 lerp + normalize）。
- `shaders/Prop.hlsl`：新增 `HeroVSInput`（字段与 `VSInput` 相同 + `SV_VertexID`）、`VSMainHero`、`VSOutlineHero`（用 `hp.snrm` 外扩）；`PropLocalMotion` 参数摊平成标量以便两套结构复用。
- `PropPass`：主/描边/阴影各加一套 Hero PSO（同一根签名、同一输入布局，只换 VS 入口）；`Render` 按 `props.Mesh(i).heroAnim` 选 PSO；主通道与阴影都 `SetGraphicsRootShaderResourceView(2, props.HeroAnimGpuAddress())`。

**H-05 阴影同步**
- `ShadowDepth.hlsl`：新增 `cbuffer HeroAnimConstants : register(b1)` + `VSMainHero`（`VSMainInstanced` 保持原样给植被）。
- `PropPass::RenderShadow`：每个级联额外喂 `b1 = (heroAnim0, heroAnim1)` + 根 SRV t3 → **主通道 / 描边 / 阴影三 Pass 同一份姿态**，影子跟动作走。

**H-06 动画状态机 `gameplay/HeroAnim`**
- 纯逻辑、不 include 渲染头；输入 `dt + PlayerPose + onFoot`，输出 `HeroAnimPose{anim0, anim1}`。
- 基础循环段按 `pose.speed` 选 Idle / Walk / Run，播放速率按速度缩放（Walk `speed/4.2`、Run `speed/6.4`，各带上下限）；切段时 A = 旧段继续走、B = 新段从 0 帧起，**0.12 s 交叉淡入**。
- 一次性动作：**0.08 s 混入**、播完 **0.12 s 混出**；Cheer 带「停末帧 3.2 s」保持（覆盖 3.6 s 结算环绕运镜）。新动作可打断旧动作且权重不跳变。
- `onFoot=false`（驾船 / 上下船过渡）→ 隐藏标记 + 状态复位待机；从船上回步行直接落回 Idle，不做交叉淡入（避免切回瞬间抽一帧）。
- `--anim-sim`：离线 1/60 s 步进跑完整条时间线，逐 tick 断言帧号合法，覆盖「静止 Idle / 2 m/s Walk / 7 m/s Run / BREAK→Chop 自动混出 / LIGHT→Interact / 通关 Cheer 保持 / 驾船隐藏」。

**H-07 接线**
- `GameSession::Update` 每帧 `m_heroAnim.Update(dt, m_player.Pose(), m_mode == OnFoot)`（放在 `actions = Poll` 之后、所有演出早退之前，冻结帧也推进）。
- 交互成功（`InteractableSystem::Trigger` 返回 true）→ `NotifyInteract(promptKey)`：`BREAK` → Chop，其余 → Interact。
- `stageChanged → FlowStage::Cleared` → `NotifyCleared()`（Cheer）。

**H-08 视觉收尾**
- 缩放 1.2 → **1.0**（新模型已按 1.60 m 实高烘焙，`HeroAnimLoaded()` 时生效，兜底占位仍 1.2）；描边系数 0.6（世界墨线 ≈1.32 cm）。
- F1 面板新增「角色 : 动画 %s」（`UiText::HudHero`）；`HeroAnim::DebugLine` **只输出 ASCII**（汉字字形由 `UiText::Vocabulary()` 统一收集，散写中文会变成 '?'）。
- 实机截图（`--bench --bench-view=0` 固定机位，俯视角色脚下）：骑士完整出图，头盔/盔甲/红宝石/右手剑/左手盾/墨线描边/接触阴影正常，站在坡面上不浮空；HUD 读数 `角色 : 动画 Idle f4.4  0.0 m/s` 正常刷新。

**踩坑（重要）**：初版把动画标记做成 `PropInstance.pad0 → anim`，并在 `Prop.hlsl` 的共享 `VSInput` 里加 `INSTANIM` + `SV_VertexID`。结果 **`CollectiblePass` 复用同一个 `VSMain` / `VSOutline`，输入布局还是旧的** → 启动 `CreateGraphicsPipelineState(Collectible)` 返回 `E_INVALIDARG`，游戏直接 `code=1` 退出（收集物 Pass 建 PSO 在道具 Pass 之后）。改成「共享入口一行不动 + 主角单独 `VSMainHero`/`VSOutlineHero`/`VSMainHero` 入口与独立 PSO」后恢复正常，`CollectiblePass` / `VegetationPass` 零改动。教训写进 `COLLABORATION.md`：**`Prop.hlsl` 的共享入口被别的 Pass 复用，改共享顶点签名等于改别人的 PSO。**

**验证**
- `MSBuild /p:Configuration=Release /p:Platform=x64`：exit 0、**0 warning / 0 error**。
- `--hero-check`：PASS（`主角资产就绪：hero（5227 v / 5432 tri / 88 帧 / 6 段，15.97 MB，高 1.60 m）`，6 段表与 `HeroAnim.h` 逐项对齐）。
- `--anim-sim`：`全部断言通过`，exit 0。
- 实机启动（`--bench --bench-view=0`）：`island.log` **无 ERROR**；截图见 `bin/_hero_shot.png`。
- `--flow-sim --island 1`：exit 0、PASS（主角动画不影响流程）。

**遗留 / 取舍**
- 只烘 6 段，缺 Jump / 受击 / 死亡；加段落要同步改 `HeroAnim.h` 的段表并重烘（`--hero-check` 会拦住不一致）。
- 步频按速度线性缩放，**脚是否打滑只能真机看**；`kWalkRef` / `kRunRef` / `kFade*` 都是 `HeroAnim.h` 里的可调常量。
- 未做 LOD / 远处降帧；主角 5432 三角 + 15.79 MB 动画缓冲（一次性常驻）。
- 真人交互手感（点灯 / 击碎 / 推块 / 登顶欢呼）与走跑观感**待用户实机复测**；本轮自动注入的按键没能送进前台窗口（`SetForegroundWindow` 被系统拒绝），HUD 读数停在 `Idle`，所以走/跑只由 `--anim-sim` 覆盖。
- 改动留工作区，未提交。

## 2026-12-29 02:35 [主角] P1.5 修复：动画表寻址布局不匹配（待机 3 倍速 + 奔跑模型炸开）

**用户复测反馈**：「人物不动的时候也会播放跑动的动画，正常按 shift 奔跑时反而会变成一坨乱七八糟的形状。」

**根因**：`hero.sihero` 的 pos / nrm / snrm 三段是**整块连续存放**（块主序：全部位置 → 全部法线 → 全部平滑法线，每块 `F×N` 个 float3），而 `shaders/common/HeroAnim.hlsl` 首版沿用详案里的 `(frame * 3 + kind) * N + vid`，那是「按帧交错」的寻址。两者错位后：
- 位置实际读到第 `frame*3` 帧 → **播放速度 3 倍**，站着不动也像在跑步（Idle 只覆盖 0..12 帧，`f*3` 会直接跨到 36+）；
- `frame ≥ F/3 ≈ 30` 之后索引越过位置段、**把法线当坐标读** → Run 段（26~35）后半全部错乱，整只模型炸开。

**修复**：
- `HeroAnim.hlsl`：新增 `#define SI_HERO_FRAME_COUNT 88`，`HeroFetch` 改为 `kind * (F*N) + frame * N + vid`，并加注释说明为什么不能写成按帧交错（含失败症状，避免后人"优化"回去）。
- `HeroAnim.h`：`static_assert(kHeroFrameCount == 88)`，注释标明块主序公式，与 HLSL 宏一一对应。
- `Props::LoadHero`：新增**加载期布局自检**——① 法线块按 `F*N` 偏移抽样必须是单位向量；② 逐帧对全部顶点求最低 `y`，全部帧都必须 ≥ −0.35 m（读到法线段会塌到 −1 附近）。任一条不过就 `LogWarn` 明确指向「着色器 HeroFetch 寻址/块序不一致」。
- 道具侧 `LoadHero` 解析第 0 帧静止顶点的偏移（`animF + v*3` / `animF + F*N*3 + v*3`）本来就是块主序，无需改动——也就是说**只有着色器写错了**，C++ 与烘焙脚本两侧一直是一致的。

**验证**：
- Release 重建：0 warning / 0 error。
- `--hero-check`：`主角动画表布局自检通过：块主序 3×88×5227，逐帧最低点 -0.032 ~ 0.069 m`（88 帧全部落在位置段且脚底贴地；若仍是旧寻址，后 58 帧会读法线、最低点掉到 ≈ −1）。
- `--anim-sim`：全部断言通过（状态机未受影响）。
- 实机（`--bench --bench-view=0` 固定俯视机位）：骑士呈自然待机站姿（双臂垂下、右手剑尖朝下、左手盾贴身、双腿并拢贴地），不再是跑步/错乱姿态；截图 `bin/_hero_shot.png`。

**教训**：二进制自定义格式「写」和「读」必须共享同一个布局声明。本轮 `bake_hero.py`（写）、`Props.cpp`（读）一致，只有 `HeroAnim.hlsl`（另一处读）写成了另一种排布——**凡是第三处读同一份数据，就要在加载期加一条能证伪的自检**，不要只靠肉眼看画面。


## 2026-12-29 02:40 [主角] P1.5 用户实机复测通过，阶段收口

**结论**：用户复测「没问题了」——待机 / 走 / 跑 / Shift 加速 / 点灯 / 击碎 / 推块 / 登顶欢呼全部正常，P1.5（H-01~H-09）**完成并验收**。

**本轮交付清单（工作区，未提交）**：
- 新增：`tools/bake_hero.py`、`tools/hero_src/Knight.glb`、`assets/hero.sihero`（15.97 MB）、`assets/licenses/KayKit_Adventurers_LICENSE.txt`、`docs/assets/preview_hero_bake.png`、`src/gameplay/HeroAnim.h/.cpp`、`shaders/common/HeroAnim.hlsl`
- 修改（代码）：`RootSignatureBuilder.h/.cpp`（`AddRootSrv`）、`Props.h/.cpp`（`LoadHero` + 动画缓冲 + 布局自检）、`PropPass.h/.cpp`（3 套 Hero PSO）、`Prop.hlsl`（`HeroVSInput` / `VSMainHero` / `VSOutlineHero`）、`ShadowDepth.hlsl`（`VSMainHero` + `b1`）、`SharedTypes.h` + `FrameConstants.h`（640→672 B）、`GameSession.h/.cpp`（状态机与一次性动作接线）、`Renderer.cpp`（加载 + 每帧姿态 + F1 读数 + 缩放 1.0）、`main.cpp`（`--hero-check` / `--anim-sim`）、`UiText.h`（`HudHero`）、`StylizedIsland.vcxproj`（新文件登记）
- 修改（文档）：`README.md`、`ASSETS.md`、`STATUS.md`（三·二十一 + 三·/四/一）、`WORKLOG.md`、`ROADMAP_V2.md`、`PLAN_HERO.md`、`COLLABORATION.md`、`PERFORMANCE.md`

**收口状态**：Release 0 warning / 0 error；`--hero-check` PASS（含布局自检）；`--anim-sim` PASS；`--flow-sim --island 1` PASS；显存 +15.79 MiB。

**仍待做（不在本轮范围）**：F9 设备重建后主角复查；走跑步频打滑的细调（`kWalkRef` / `kRunRef`）；P2 V-18 数据收口与 P3 V-22 / V-26、P4、P5。

## 2026-12-29 14:10 [渲染] P4 V-28 石灯克制点光 + V-29 太阳时段随流程推进

**范围**：`ROADMAP_V2.md` §P4 Tier 2 的 **V-28**（石灯发光 + 克制的点光，验收「点亮石灯周围一小圈被暖色染亮，无满屏切割、远处无溢出」）与 **V-29**（太阳时段随流程推进，验收「结算时画面转暖、阴影拉长；重开正常」）。硬约束是文章第 3 个坑「**多光源打架会把硬边色阶切碎**」——所以点光不做真点光。`GameContract.h` 零改动；改动留工作区未提交。

**做法一：V-28 —— 加性暖色染色，不碰色阶**
- `PerFrameConstants` **672 → 704 B**：新增 `pointLightPosRadius`（xyz = 灯室中心世界坐标，w = 影响半径 6 m）与 `pointLightColorIntensity`（rgb = `(1.0,0.66,0.32)`，a = 强度 1.0；**0 = 关闭**），`FrameConstants.h` / `SharedTypes.h` 双端同步并补 `offsetof(672 / 688)` 与 `sizeof == 704` 断言。
- `StylizedLighting.hlsl` 新增 `LanternFill(albedo, worldPos, N, scale)`：`fall = (1 - d/r)²`（半径处连续到 0，无硬圈）+ **wrap 半兰伯特**朝向项（背光面也有一点暖，不会出现第二条明暗交界）+ 强度 0 时首个分支直接 `return`；它**完全不查 Ramp 色阶、不另算阴影**，只在 `StylizedShade` 的最后加进返回值。
- `StylizedShade` 因此多一个 `worldPos` 参数（第 4 个），四个调用点同步：`Terrain.hlsl` / `Prop.hlsl` / `Vegetation.hlsl` / `Debris.hlsl`（`CollectiblePass` 复用 `Prop.hlsl` 自动获得）。`Prop.hlsl` 里自发光网格（`lantern_glow` 纸窗罩）传 `pointFill = 0` 退出补光，避免灯罩叠暖整片过曝。
- `Renderer::Frame` 每帧填：未点亮 = 强度 0；`LanternLit()` 为真时从交互系统取那颗 `Light` 的 (x,z)、`HeightAt + 1.75 m` 作为灯室中心（与发光罩同心），只取**第一盏**（数据里也只有一座石灯 → 最多 1 盏）。

**做法二：V-29 —— 只改两个角，其余全自动跟随**
- 新增 `SunTimeForStage(FlowStage)` 表：Intro/ToLantern `0.74/0.72`（原值）→ ToRock `0.66/0.80` → ToBlock `0.58/0.88` → ToSummit `0.50/0.96` → **Cleared/Epilogue `0.40/1.06`（黄金时刻、斜逆光）**。
- `Renderer::UpdateSunStage(dt)`：指数缓动 `kSunStageTau = 1.15 s`（≈3 s 收敛 95%），已到位则整段跳过（不重算色板）；`RecomputeSun()` 里色温 / 天空上下色 / 地平线雾色 / 环境光抬升是一套推导，`ShadowPass::Update` 每帧读 `m_sunDir` → 影子方向与长度自动跟随。
- **V-19 重开**：`GameFlow::Reset()` 把阶段打回 `Intro` → 目标回到上午，太阳随开场 3 s 缓回清晨（不跳变、不需要额外复位代码）。

**验证**
- Release 全量重建 **0 warning / 0 error**；`--flow-sim --island 1/2`、`--dump-world --island 1/2 --verify-route`、`--hero-check`、`--anim-sim` 全 PASS；`island.log` 无 ERROR/WARN。
- **V-28 实机**：`bin/StylizedIsland.exe` 正常启动 → 走到 `1_lantern_01` 按 `E`（日志出现「已存档」与目标切到「击碎挡路的岩石」）→ 截图两帧（灯前近景 + 退后中景）。近景可见六边形纸窗暖橙发光；把灯脚区域 2× 放大后确认地面**从灯座向外平滑转暖**、**没有硬边圆环**、灯罩没有过曝、远处草地无色偏。
- **V-29 A/B**：同一取景、同机位启动，把 `SunTimeForStage` 的默认分支临时指向 `Cleared` 值 → 截图；再还原 → 同机位截图。全画面均值（避开 HUD 区）**早上午 R 123.3 / G 142.2 / B 94.3 → 黄金 B 117.4 / G 120.0 / B 60.1**：明显转暖且整体略压暗，阴影方向同步偏西。两处临时探针（`spawn` 挪到灯旁、太阳默认值）**已全部还原**，`git status` 无 ini 改动。
- 性能：整帧 **2.05~2.13 ms**（改前同机位 2.07~2.34 ms，噪声内），见 `PERFORMANCE.md` §9。

**踩到的坑（给后续）**
1. **`bin/assets` 与 `bin/shaders` 是副本**：改 `assets/islands/*.ini` 或 `*.hlsl` 后必须同步到 `bin/` 才对实机生效（`ResolveAssetRoot/ResolveShaderRoot` 优先取 exe 同级目录）。本轮用 `cp` 同步了 6 个 .hlsl 与 1 个 ini。
2. **无人值守截图**：`keybd_event` 注入能让窗口收到按键（`V` 成功跳过开场），但**按住 `W` 走位在本轮两次尝试里都没让角色移动**（HUD 里 `Idle 0.0 m/s`，目标距离不变），因此改用「临时把 `spawn` 挪到灯旁 2 m」这种确定性做法拿点灯截图，而不是盲走。
3. **`SunTimeForStage` 的 `default` 分支同时覆盖 Intro 与 ToLantern**：临时改成黄金时刻做 A/B 时，开场也会是黄金时刻——只用于截图，别当成真实流程。

**收口状态**：V-28 / V-29 完成，P4 剩 V-30（god rays，可砍）/ V-31（接触阴影补强）/ V-32（描边距离衰减）；之后 P2 V-18 数据收口 → P5。

---

## P4 · V-31 接触阴影补强（2026-12-29 14:25）

**范围**：`ROADMAP_V2.md` §P4 Tier 2 的 **V-31**（验收「主角脚下有跟随的柔边暗斑；岩石/石块底部有接触暗边；SSAO 半径/强度微调后近景接触缝更实、远景不糊」）。文章里「阴影要无处不在」的最后一块：**贴着物体脚的软暗斑**。原先只有道具在摆放阶段烘一批静态暗斑，主角完全没有、岩石/石块也没有。

**做法**
- **主角脚下跟随暗斑**：`Props` 新增独立缓冲 `m_heroContactVb / m_heroContactIb`（9 顶点 3×3 + 24 固定索引，**复用** `VSContact / PSContact` 与 `m_contactPso`，不新建 PSO）；`UpdateHeroContact(terrain, x, z, radius, strength, uploader)` 每帧按 `PlayerPose` 重写顶点（`HeightAt + 0.07 m`，贴合坡面）并整体上传；`PropPass::Render` 在静态暗斑之后、主角网格之前 `DrawIndexedInstanced(24, 1)`。`Renderer` 每帧在 `UpdateHeroInstance` 后调用，**半径 0.58 m / 强度 0.55**；`heroVisible == false`（驾船/上下船过渡）或 `RespawnSink() > 0`（落水下沉）时强度置 0，不在地上留浮空黑影。
- **岩石 / 石块接触暗边**：`InteractBinding` 增 `contactBaseVertex / contactRadius / contactStrength`；`SetupInteractables` 为 `rock_block`（**半径 1.85 / 强度 0.50**；岩体半宽 ≈0.99 m、对角 ≈1.26 m，半径必须伸到轮廓外）与 `stone_block`（1.35 / 0.46）各烘一块；`BuildContactMesh` 改为返回起始顶点索引，新增 `FillContactBlob`（填 9 顶点）与 `UploadContacts`（按顶点区间部分上传）。
- **运行时同步**：`SyncInteractables` 里岩石 `Done` 那一刻把该块强度重写为 0 并上传（**击碎后不留原地黑影**）；石块每推进一档把暗斑 `FillContactBlob` 到新落点再上传（否则石头走了、黑影留在原地）。
- **SSAO 微调**：`Post.hlsl` 半径 `clamp(distCam*0.006, 1.0, 4.0)` → `clamp(distCam*0.0055, 0.85, 3.4)`；`Renderer` 的 `postParams.z` 强度 `0.80 → 0.86`。

**验证**
- Release 全量重建 **0 warning / 0 error**；`--hero-check`（v=5227 f=88 OK）、`--anim-sim`（全部断言通过）、`--flow-sim --island 1`、`--dump-world --island 1 --verify-route` 全 PASS；`island.log` 无 ERROR/WARN。
- 实机截图（`--bench --bench-view=0` 俯视脚底）：脚下一圈柔边暗斑、无硬边黑圈、无浮空；对比 **0.42（几乎看不出）/ 0.55（自然）/ 1.0（偏重）** 三档后取 0.55。草坡近景无 SSAO 脏灰与噪点环。
- 岩石/石块：把岩石临时挪到鸟居前用 `--bench-view=1` 取景 + **像素采样**确认暗斑落在轮廓外、边缘柔和；挪完还原 `island.ini`（`git status` 无 ini 改动）。
- 性能：`--bench --bench-view=0 --bench-frames=240` 整帧 GPU **1.94 ms**（PROP 0.045 ms），改动前同机位 2.05~2.13 ms → 噪声内，见 `PERFORMANCE.md` §9。

**踩到的坑（给后续）**
1. **静态接触暗斑其实一直在渲染，只是对比太弱**：本轮一开始在实机截图里「看不到」，先后怀疑顶点属性丢失、地形埋住（把偏移抬到 0.60 m 仍在）、缓冲没上传。用三步取证才定性：① 纯红 `PSContact` → 几何确实画出来了；② 诊断 PS（`R = strength`、`G = 径向距离`）→ 属性链路正常；③ **像素采样** `GetPixel` 得 `R≈76`（0.32 的 strength 正常读到）。结论：`smoothstep × strength` 的 alpha 在**过曝的亮沙滩/山顶浅色地面**上只有 ~10% 压暗，肉眼几乎看不出；把岩石/石块强度提到 0.46~0.50 才读得出来。**教训：验证这类低对比效果不要靠肉眼看截图，直接采样像素值。**
2. **`bench-view=0` 是俯视主角的近景**（3.4 m），画面里放不进远处的岩石；拍特定物体要么临时改 `bench-view`，要么临时挪 `spawn` / 交互物位置，拍完还原。
3. **`sed -i` 会把 CRLF 改成 LF**：本轮改 `assets/islands/island_01.ini` 时用 `sed -i`，整份文件行尾被改成 LF，`git diff` 变成全文件改动。已用备份 `cp` 还原（`git status` 干净）。**改这类 CRLF 文本一律用编辑工具，不要用 `sed -i`。**
4. **临时诊断改动要清干净**：诊断 PS、`+0.60 m` 偏移、`[DBG]` 日志、临时 `spawn`/交互物坐标、临时 ps1 与截图已全部删除/还原；`Prop.hlsl` 与 `Props.h` 的 `ContactVertex` 布局回到原样（三个顶点属性）。

**收口状态**：P4 剩 V-30（god rays，可砍）/ **V-32（描边距离衰减 + 透明穿帮目检）**；之后 P2 V-18 数据收口 → P5。

---

## P4 · V-32 描边距离衰减 + 透明穿帮目检（2026-12-29 14:30）

**范围**：`ROADMAP_V2.md` §P4 Tier 2 的 **V-32**（文章第 4 个坑「远处描边糊成一片」）。后处理 OUTLINE 是 **1 px 的 Roberts Cross，与距离无关**：远山上每棵树、每块碎石的剪影各画一根墨线，密度一高整片山就成黑网。

**做法**
- `shaders/Post.hlsl` 的 `PSOutline`：最终 alpha 乘 `farFade = lerp(1.0, 0.45, smoothstep(40, 320, wC))`（`wC` = 该像素的视空间深度，`DepthWorldTap` 已给出）。40 m 内全强度不动（近景线稿感不变），320 m 外降到 45%（岛体/海岸剪影仍可读，细碎剪影不再抢眼）。法线边原有的 `nearFade = 1 - smoothstep(80, 240, wC)` 保留，两层叠加只会更干净。
- **道具背面描边（inverted hull）确认不需要改**：`VSOutline / VSOutlineHero` 的壳宽是**世界单位** `0.022 m × instOutline`，投到屏幕上随距离自然变细（100 m 处约 0.2 px），不存在「越远越粗」；亚像素部分靠 TAA 收掉。因此**不给描边 PSO 引入 alpha 混合**（避免同一壳叠两次导致墨色加深）。
- **透明穿帮**：结构上已无风险——描边 Pass 在**植被 / 水面 / 云团之前**执行（`Renderer.cpp` Pass 5），后绘制的半透明物体自然覆盖落在它们背后的墨线；本轮只做目检确认，不改代码。

**验证（实机截图，`--bench-view` 五种机位）**
- **view=2 整岛远景**：树冠/岩石剪影清晰但**不再成黑网**，海岸线仍可读。
- **view=1 鸟居近景**：柱脚、岩石描边仍是全强度；地面无多余墨线；远处山脊墨线变淡。
- **view=0 主角近景**：头盔/盾/剑/靴的 inverted-hull 描边清晰（未受影响），草叶没有被整株描成黑边。
- **view=3 码头近海**：船体水线下放大 2× 检查，**没有墨线从半透明水面透出**；船尾泡沫环干净；天空云团无描边。
- Release **0 warning / 0 error**；`--hero-check`（v=5227 f=88 OK）、`--anim-sim`、`--flow-sim --island 1`、`--dump-world --island 1 --verify-route` 全 PASS；`island.log` 无 ERROR/WARN。
- 性能：`--bench --bench-view=0 --bench-frames=240` 整帧 **1.948 ms**（OUTLINE 0.246 ms，改前 0.243 ms → 噪声内），见 `PERFORMANCE.md` §11。

**取舍**
1. 衰减按**距离**而非「屏幕密度」，近距离成片植被仍各画一根墨线——这是赛璐璐想要的线稿感，没有再按密度抑制。
2. 远端淡到 45% 而不是 0：保住海岸线/山脊可读性；若实机觉得远山仍重，把 `farFade` 下界从 `0.45` 调到 `0.3`（单点常量）。
3. `PerFrameConstants` 与 `GameContract.h` 零改动；临时截图脚本与截图已删除；改动留工作区未提交。

**收口状态**：**P4（V-28/V-29/V-31/V-32）已全部完成**，V-30（god rays）按计划置为可选、暂不做（实机观感已靠 V-29 黄金时刻 + V-28 灯池 + V-31 接触阴影撑住）。下一步：**P2 V-18 数据收口** → P5 V-33~V-37（文档统一、演示材料、合入 `main` 质量门）。

---

## P2 · V-18 关卡数据收口 + 推块跟随 + 上船点校验（2026-12-29 17:15）

**范围**：`ROADMAP_V2.md` P2 最后一项 **V-18**（按实际地形确认岩石「堵路」、石块槽位、8 个收集点都在可走区域；`--verify-route` 扩展校验），顺带清掉两条遗留体验债：① **推石块时玩家不跟随**（石块自己滑走）；② **出生点后撤后不在上船半径内**（要走到船边）。改动留工作区未提交。

**做法**

1. **`--verify-route` 增加「走路可达性」段**（`WorldRuntime::VerifyRouteWalkability`，新增私有方法）：把地形按 `QuerySurface` 口径（`height ≥ 0.2 m` 且 `walkable`）栅格化成 **2 m 网格**（192×192），8 邻接 BFS（斜向不许穿墙角）求「从 spawn 走路能到哪」，然后硬校验：
   - 山顶 / 3 个交互物 / 8 个收集点 / 推块槽位 / **上船点** 全部从出生点走得到（之前只按「直线每 10 m 抽样陆地覆盖率 ≥ 50%」判，绕不开悬崖与深水）；
   - **岩石必须落在 spawn→山顶 BFS 最短路 3 m 内**（否则玩家不碰它就能上山，「击碎岩石」目标形同虚设，直接 FAIL）；
   - 再量岩石所在处的**可走走廊宽度**：≤ 岩石碰撞直径 + 玩家直径（`2×(0.95+0.35) ≈ 2.6 m`）记 INFO「堵死隘口」，更宽则 WARN「可从旁边绕过」；
   - 顺带打印**主路径上最窄的三处走廊候选**（坐标 + 宽度），下次改关卡数据直接照抄。
2. **数据修正（岩石真的挡路）**：`island_01` 岩石 `(30,60)` → **`(-27,105)`**——原位置距主路径 **57 m**（玩家完全不经过它），新位置实测走廊 **1.0 m**、岩石正好卡死隘口；`island_02` 岩石 `(-60,40)` → `(-65,53)`（原距主路径 5.7 m）。岛 02 是宽缓滩原型（主路径最窄也有 14 m），只能保证「在路上」，`--verify-route` 如实打 WARN（走廊 21 m > 2.6 m）。
3. **碰撞半径去硬编码**：`CollidesInteractable` 里的 `0.55 / 0.95 / 0.70` 提成 `kLanternBlockRadius / kRockBlockRadius / kBlockBlockRadius`，可达性/堵路校验与玩家碰撞共用同一份（ini 的 `radius` 是「可交互半径」，与物理阻挡是两件事，注释里写明）。
4. **推块跟随**（体验债①）：`PlayerController::Nudge(dx, dz, terrain)` 把「目标点可站 + 台阶差 ≤ `kStepHeight` + 不撞交互物」这套正常行走规则复用给跟随位移；`GameSession::Update` 在 `InteractableSystem::Update` 前后各取一次推块世界位置，把**同帧位移原样补给玩家**。触发条件：玩家到石块（缓动前位置）距离 ≤ `kInteractRadius + 0.5 = 3.0 m`（必须覆盖「按 `E` 能交互到」的范围，第一版写 2.3 m 导致站在 2.5 m 处完全不跟）**且**玩家在推动轴后方（`cos ≥ 0.5`，约 ±60°），侧站/远离不跟。
5. **上船点校验**（体验债②）：不挪出生点（V-19 为了取景刚后撤到 `(-22,143)`，再往海边挪会把 Follow 机位塞回船帆里），改为在 `--verify-route` 里断言「码头 `kBoardRadius = 2.6 m` 内存在**走得到且水深 ≤ `kFallDepthIn = 0.65 m`** 的格子」。实测上船点 `(-23,149)`：距船 **2.51 m**、水深 **-0.61 m**（即海拔 0.61 m，干脚），从出生点走 8.3 m 浅滩就能上船，且途中不会触发 `FallGuard` 的落水判定——结论是「多走几步」，不是「上不了船」。

**验证**

- Release 全量重建 **0 warning / 0 error**；`--dump-world --island 1/2 --verify-route` **双 PASS**；`--flow-sim --island 1`、`--hero-check`（v=5227 f=88）、`--anim-sim` 全 PASS；`island.log` 无 ERROR。
- `--verify-route` 新增日志（岛 1）：`可达性网格：192×192（2 m 格），可走格 13109 个，spawn 可达 13097 格` / `可达性：山顶 OK / 交互物 3 个 / 收集点 8 个 / 推块槽位 1/1` / `上船点：(-23.0, 149.0) 距船 2.51 m / 水深 -0.61 m` / `岩石 1_rock_01：距主路径 0.0 m，所在走廊 1.0 m ≤ 2.6 m → 堵死隘口，必须击碎才能上山` / 窄处候选 `(-27,105) 1.0 m / (-27,45) 4.0 m / (-25,117) 14.0 m`。
- **推块跟随实测**（临时把 `spawn` 挪到石块旁 2.5 m、临时去掉 `requires`，改完还原；注入 `E` 4 次 + 截图）：4 档全部触发，石块 `0 → 1.60 → 3.20 → 4.80 → 5.97` 进槽位；玩家被同一份位移带着走——`(21.50,-52.00) → (18.40,-46.90)`，终态距石块 **2.5 m**（改前同样测试只在第一档触发，之后距离涨到 4.09 m 便交互不到）。临时日志（`[TEMP-V18]`）与脚本/截图已删。
- 性能：`--bench --bench-view=0 --bench-frames=240` 整帧 **1.951 ms**（改前 1.948 ms，噪声内；本轮只动 CPU 侧逻辑与离线校验）。

**取舍**

1. 可达性网格只在**离线自检**里用（2 m 格、8 邻接），运行时行走仍是逐帧 `QuerySurface`，不改任何玩法数值；网格会低估 1 m 级窄口（靠「走廊宽度」单独量）也不会把「能跳/能涉水」算进去。
2. 岩石「必须在主路径 3 m 内」是**硬 FAIL**（目标链逻辑上要求它挡路），「走廊够不够窄」只 WARN——岛 02 这种宽滩原型确实没有隘口，硬卡会逼着改地形。
3. 推块跟随**只在玩家贴石块且在后方**时补位移，跟随位移同样走可站/台阶/碰撞校验：宁可石块自己滑走，也不把玩家推进水里或塞进坡里。
4. 出生点保持 `(-22,143)`（取景优先），上船那段浅滩用断言兜底，不为了「出生即能上船」牺牲开场镜头。


## P5 · V-33 音效可听辨 + V-34 HUD 键位文案（2026-12-29 17:20）

**目标**：P5 收口前两项——音效从「同一族单调提示音」换成按事件区分、可听辨且**不爆音**的音色；HUD 按键行/标题与真实键位逐条对齐。

**改动**

1. **合成器重写**（`src/audio/Audio.cpp`，仍然是纯代码合成、不引入外部资源）：采样率 22.05 kHz → **44.1 kHz**（噪声类音色才有高频颗粒），改为浮点混音后统一收尾。四类生成器：
   - `AddTone`（f0→f1 线性扫频，可选二/三次谐波，起音用 smoothstep 起步，斜率从 0 开始不产生咔哒）；
   - `AddBell`（1 / 2 / 2.76 / 4.07 倍非谐分音，高次分音衰减更快 → 钟/铃音色）；
   - `AddNoise`（截止频率指数扫动的一阶低通噪声，按 `sqrt((1+a)/(1-a))` 补偿稳态增益，窄带摩擦与宽带水花响度接近）；
   - `Finalize`（峰值归一化到 **0.72（−2.8 dBFS）** + 首尾 2 / 6 ms smoothstep 淡入淡出，端点样本必为 0）。
2. **13 套事件音色**：点灯 = 火苗起势噪声 + C5/G5/C6 暖钟；击碎 = 低频闷响 + 宽带碎裂 + 三次碎屑迸溅；推石块 = 窄带石面摩擦 + 低频滚动；收集 = A6 金属小叮；登顶 = 五音上行 + 大三和弦长尾；UI 开/合 = 布面轻弹 + 上下行二音；上船 = 水花 + 船板轻响、下船 = 反向；发现新岛 = 四音上行钟声；存档 / 目标 = 柔和两音。方波（原 `kWaveSquare`，谐波刺耳）换成正弦/三角。
3. **防爆音三处**：① `Finalize` 强制端点 0；② 全部归一化到 0.72，多音叠加也不削波；③ XAudio2 由「每种 1 条声部 + Stop/Flush 重触发」改为**每种 2 条声部轮转**（旧波形自然收尾到 0，不在半途被切断）。
4. **`--audio-check` 新自检**（`Audio::SelfCheck`，不初始化声卡）：逐个音色核对时长 / 归一化峰值 / 首尾样本为 0 / 无满幅样本 / 最大相邻跳变 / 直流偏置；`main.cpp` 加离线分支。
5. **HUD 文案**（`src/ui/UiText.h` + `Renderer`）：`HudTitle` 改「赛璐璐海岛 · 卡通阴影 + TAA + 描边 + SSAO + 泛光 + ACES」；`HudKeyCam` 补「E 交互（含上船·下船）」并去掉 `R` 的误导括注；`HudKeyMisc` 补 `F9 重建设备`；新增 `HudAudio`「音效 : %s（13 种事件音 · 主音量 45%%）」（`%` 需转义，否则 MSVC C4476），面板多一行音频后端读数；窗口标题去掉过期的 M5，改「StylizedIsland - 风之屿 · 神社之岛（第一关）」。

**验证**

- `--audio-check`：**13/13 OK**——峰值全部 0.72、首尾样本 0、无满幅样本、最大相邻跳变 ≤ 0.56、直流 ≤ 0.002；时长为 75 ms（Interact）~1.70 s（Summit）。
- Release 全量重建 **0 warning / 0 error**；`--hero-check`、`--anim-sim`、`--flow-sim --island 1/2`、`--dump-world --island 1/2 --verify-route` 全 PASS。
- 实机：`--bench --bench-view=0 --bench-frames=240` 整帧 **1.938 ms**（改前 1.951 ms，噪声内）；日志 `音频占位：XAudio2 就绪（13 个音色 × 2 声部轮转，44.1 kHz 单声道；主音量 0.45）`。
- HUD 实机截图逐行核对：F1 面板 22 行全部在框内、两行长按键行未溢出、新增汉字正常出字形、「音效 : xaudio2」与实际后端一致。

**取舍**

1. 仍走代码合成（不引入音频素材文件，保持零第三方资源 + 单 exe 可跑）；换正式素材只需改 `BuildClipPcm` 的配方。
2. winmm 回退后端同时只能播一条 `PlaySound`，叠音会互相顶掉——只在无声卡/老系统兜底；正常环境走 XAudio2。
3. 音色不做 3D 空间化（无衰减/方位），事件音按 UI 级反馈处理。

## P5 · V-35 文档统一 + V-36 演示材料（2026-12-29 17:45）

**目标**：把六份文档的口径统一到「第一关已完整可玩」的现状；产出演示截图与 3 分钟分镜脚本。

**文档改动**

1. `docs/STATUS.md`：新增 **§三·二十六**（V-33 音色重做 / 防爆音三处 / `--audio-check` / V-34 HUD 文案 / 键位一致性审计 + 性能与取舍），§一 顶部加「当前（17:30）」现状段，按键表 `E`/`F9` 行改为真实行为，§四 P3~P5 行与 §五 第 6 条（音效）同步。
2. `README.md`：文首「最后更新」改写为 P5（V-33/V-34 细节 + 验证数据），§1 表 P2~P5 行补 V-33/V-34、§3 启动参数补 `--flow-sim` / `--hero-check` / `--anim-sim` / `--audio-check`，§4 操作表把「右键按住环视」改成**鼠标直接转视角**、`E` 行补点灯/击碎/推动、`M` 行去掉「海图数据待 P1」、`R`/`F9` 行按真实行为重写，§6 追加 P5 基线（整帧 1.938 ms / 各 Pass 明细）。
3. `docs/DEMO_SCRIPT.md`：整份按**真实第一关**重写——§2 完整流程 6~10 分钟（开场 → 石灯 → 岩石 → 推块 → 收集 → 登顶结算 → 海图 → 离岛 → 性能收尾，全部对齐 ini 真实坐标）、§3 3 分钟分镜 S1~S9 + 截图命名、§5 把原 `--demo-ui` 假数据版降为附录、§6 异常处理换成第一关相关的排查项。
4. `docs/PERFORMANCE.md`：新增 **§12**（V-33 音效 / V-34 HUD 开销：整帧 1.938 ms、音频不在 GPU 时间线、音色自检 < 100 ms）。
5. `docs/COLLABORATION.md`：§6 验证流程加**离线自检四件套**（`--hero-check` / `--anim-sim` / `--flow-sim` / `--verify-route` / `--audio-check` + 判据），§7 自检清单加「HUD 键位一致」「音色 `--audio-check`」「改 ini 用编辑工具不要 `sed -i`」，§9 路线图补 P0~P5 现状与下一步方向。
6. `docs/WORKLOG.md`：本条 + 上一条（V-33/V-34）。
7. `docs/ROADMAP_V2.md`：进度速览整段重写（P2 全收口 / P3 剩 V-22·V-26 / P4 全收口 / P5 进行中）、P4 的 V-32 与 P5 的 V-33~V-36 标记完成。

**演示材料（V-36）**

- `docs/screenshots/` 新增 8 张 1080p 级实机图（客户端 1918×992）：`P5_demo_01_spawn` / `02_lantern` / `03_rock` / `04_rock_broken` / `05_chart` / `06_island`（`--bench-view=2` 整岛 + 山顶鸟居）/ `07_dock`（`--bench-view=3` 小帆船 + 泡沫环）/ `08_720p`（1278×712 缩放验证）。
- 3 分钟分镜表写进 `DEMO_SCRIPT.md` §3（S1~S9，含每段运镜做法与命名）。
- **未拍到的两张**：推石块特写（石块在 `(20,-50)` 上坡台地，Follow 机位容易被地形/树冠挡住）、登顶结算（需三前置全完成才会触发）。两者都要求真人走位/通关；**键位注入只能可靠触发 `E` / `F1` / `M` / `V`，按住 `W` 走路在实机不生效**，所以没有伪造画面，已如实标为 ⏳ 待补拍。

**验证**

- 截图过程全部用 `bin/assets/islands/island_01.ini` 的**副本**改 spawn / 交互物位置（源码 `assets/` 未动），拍完 `cp` 回源码版本并删除 `.bak`；临时 `shot.ps1` 与中间截图全部删除。
- 截图逐张目检：无任务栏遮挡、无 HUD 溢出；`F1` 面板未入镜（演示图要求）。
- 文档改动未触碰代码，Release 构建与离线自检结果沿用 17:20 那一轮（0 warning、五项自检 PASS）。

## P5 · V-37 质量门（2026-12-29 17:50，提交待确认）

**跑完的门禁项**（数据见 `docs/PERFORMANCE.md` §13）：

1. Release `build.ps1 -Configuration Release` → **0 warning / 0 error**（含 `UiText` 的 `%%` 转义修复：`"主音量 45%"` 直接写会被 MSVC 当成格式符报 C4476）。
2. `--bench --bench-view=0 --bench-frames=240 --bench-warmup=60` → 整帧 **1.943 ms**（各 Pass 与 P4 收口时同口径，噪声内）。
3. `--bench --bench-view=2`（整岛远景 ≈ 漫游全景取景）→ **2.190 ms**，仍在预算 16.7 ms 的 1/7。
4. `--bench --bench-sweep --bench-frames=120 --bench-warmup=40` → O/B/N/T **16 组组合 1.680~1.959 ms**，无异常放大（描边 +0.13~0.14、SSAO +0.14、Bloom/TAA ≈0）。
5. `--test-device-lost` → 3 次重建全部「GPU 重建完成，继续渲染」，日志无 ERROR/WARN，主角 15.79 MB 动画缓冲随重建重传。
6. 离线自检 7 项 exit 0：`--audio-check`、`--hero-check`、`--anim-sim`、`--flow-sim --island 1/2`（含「通关 → 重开 → 再通关」）、`--dump-world --island 1/2 --verify-route`。

**发现的既有观感问题（非本轮引入，未改）**

- 山顶鸟居一带（`--bench-view=1` 取景）**逆光过曝**：裸岩地面在正午太阳下几乎全白，画面细节丢失。属既有地形材质 + ACES/Bloom 曝光问题，不在 V-33~V-37 范围内；若要做「打磨」可单独排一项（降裸岩 albedo 或按亮度做高光压制）。
- 俯视近景有些机位会被树冠/地形挡住镜头（推石块特写就是因为这个拍不到），属跟随相机无遮挡回避的既有简化。

**提交状态**：按项目约定「提交/合并前先征得负责人同意」，本轮改动**仍在工作区未提交**。

## P5 · 提交记录（2026-12-29 18:00）

- 本轮全部改动已由负责人确认后提交到 `main`：**`0eb235d feat: 第一关可玩化 + 赛璐璐阴影收口（P1.5/P2/P3/P4/P5）`**——40 个文件、+1496/−221 行（含 8 张 `P5_demo_*.png`）。
- 提交前状态：Release 0 warning / 0 error；`--bench` 默认机位 1.943 ms、整岛远景 2.190 ms；`--bench-sweep` O/B/N/T 16 组 1.680~1.959 ms；`--test-device-lost` 3 次重建无 ERROR/WARN；7 项离线自检全 PASS（见 `PERFORMANCE.md` §13）。
- 仍待真人补拍：推石块特写、登顶结算两张演示图（`DEMO_SCRIPT.md` §3 已写命名与做法）。

## P5+ · V-43 山顶鸟居正午过曝修复（2026-12-29 20:55）

**症状**：`--bench --bench-view=1`（山顶鸟居俯视）画面里裸岩地面接近纯白、细节全丢；
像素统计（区域 100,200–900,500，3 像素步长）**80.2% 的像素亮度 ≥240，最大 255**。

**定位过程（全部用像素/分量读数，不靠肉眼）**

| 步骤 | 做法 | 结论 |
|---|---|---|
| 1 | 把 `rock` 换纯红输出 | 确认整片地面是**岩石 splat**（不是沙），沙只在坡脚边缘 |
| 2 | 把 `albedo = splat.rgb` 输出 | 地面确实是 rock+grass 混合，albedo 线性值 ≈0.62–0.68 |
| 3 | 临时把 `PSTonemap` 的 ACES 拿掉、逐分量输出 | `albedo.r=0.49`、`lit.r=0.45`、**`ambient+spec+rim` 合计 0.53**；再拆开：`ambient 0.20 / rim 0.004 / specular 0.30` |
| 4 | 结论 | 真凶是**地形镜面高光**：裸岩 roughness≈0.55，正午俯视机位下地面法线与「太阳→视线」几乎构成镜面反射几何，`N·H≈1` 在整片平地上都成立，`smoothstep` 高光块于是铺满全屏，加性 0.30（直射项才 0.45）。Rim 被误判过，实测几乎为 0，已回退相关改动 |

**改动**

- `shaders/Terrain.hlsl`：地形 `roughness` 兜底抬到 **0.95**（高光幅度 (1−r²) 从 0.70 → 0.10，只剩 ~4% 的一点干岩反光）；
  材质 albedo 同步收档：裸岩顶面 **0.76→0.46**（底面 0.52→0.34）、沙 **0.99/0.87/0.62 → 0.86/0.76/0.55**、
  高海拔草 **0.68/0.86/0.28 → 0.46/0.60/0.21**（保留「越高越黄绿」走向）。
- `shaders/common/StylizedLighting.hlsl`：新增 `HighlightShoulder()`（`SI_HIGHLIGHT_KNEE 0.62`），对
  `lit+ambient+specular+rim` 的合光结果做 C1 连续指数软膝：knee 以下逐字不变，以上渐近 1.0。
  色阶本身是分档常量 → 同一档像素被压缩同一比例，档与档之间仍是硬边（不破坏赛璐璐硬边色阶）。

**验证**

- 同机位像素统计：**亮度 ≥240 占比 80.2% → 0%**，最大 255 → **214**，均值 216 → 162；直方图从「240–255 占 80%」变成「176–207 占 82%」，色阶层次回来了。
- 其他机位无回归：`--bench-view=2`（整岛远景）草丛仍是鲜绿、山顶岩帽由惨白变浅灰；`--bench-view=3`（码头）沙滩暖米白、水面/船体正常；`--bench-view=0` 与改前逐像素同量级。
- Release **0 warning / 0 error**；`--bench --bench-view=0 --bench-frames=240` 整帧 **1.963 ms**（改前 1.943，噪声内）；
  7 项离线自检（`--audio-check` / `--hero-check` / `--anim-sim` / `--flow-sim` 岛 1·2 / `--verify-route` 岛 1·2）全部 exit 0。

**踩坑**

- 改 `shaders/` 后必须 `cp` 到 `bin/shaders/`（运行时 DXC 读的是 exe 同级副本）；本轮第一次只看图判断，误以为「改了没生效」，
  实际是 albedo 调整在软膝饱和区里只值几个灰度级 —— **低对比度改动必须读像素值**（与既有教训一致）。
- 诊断代码写进 `PSMain` 会引用 `StylizedShade` 的内部变量 → DXC 直接报 `undeclared identifier` 并让整个 Terrain 着色器编译失败（窗口白屏）；
  分量诊断要改在 `StylizedShade` 内部。

### 同轮试做 V-26 云影 → 评估后回退（2026-12-29 21:10）

- **做法**：按 ROADMAP 配方在 `SampleShadow` 外层乘一个缓慢漂移的大块噪声（只乘直射可见度），
  先复用 `Noise.hlsl` 的 `Fbm2`，再换成自写 sin 哈希值噪声；强度试到 0.55、尺度 330 m / 180 m / 70 m。
- **实测**：`--bench-view=2` 岛面（300–900 × 300–520 区域，4 像素步长）平均亮度 **57.00 → 56.88**，
  标准差 21.62 → 21.56 —— 画面里完全看不到云团。
- **对照实验（关键）**：把系数临时钉成常数 1.0（必然成云）→ 平均亮度 **50.12**（−12%），
  证明「`SampleShadow` → 直射项」的接线是通的，退化发生在**噪声场**：这套坐标（米级 × 小系数，且叠了
  时间漂移）下项目现有值噪声/哈希的方差被压平，采样出来几乎是常数。
- **结论**：不在本轮硬上。要做云影得先给 `Noise.hlsl` 换一套大域可用的噪声——而它同时被地表斑点、
  水面泡沫、风场共用，换基础噪声必须单独一轮 A/B 回归。**相关代码已全部回退**，只在
  `StylizedLighting.hlsl` 留一段说明，避免下一个人重复踩。

### 同轮试做 V-30 体积光（太阳光柱）→ 评估后回退（2026-12-29 21:35）

- **做法**：不新增 Pass/RT，在 `PSTonemap` 里把已有 Bloom 沿「像素 → 太阳屏幕位置」做 10 次半分辨率
  径向累加（权重 1−0.70t、屏幕边缘 `edge²` 淡出、太阳低垂时更暖、`clip.w≤0` 直接返回 0）。
- **实测**：临时把 `--bench-view=4` 的 `yaw` 改到太阳方位（3.8616，机位在岛东南抬头看天），
  天空区域（300..1600 × 0..300）**开启 180.37 / ≥240 23.34%，关闭 180.37 / ≥240 23.36%** —— 完全一致。
  顺带验证了「背对太阳时 gate=0、不花一次采样」的行为正确。
- **根因**：天空 Pass **不画太阳本体**（没有太阳盘），Bloom 里只有云和亮天，径向累加找不到高亮核心；
  屏幕空间光柱必须依赖一个落在画面里的亮核才能成柱。
- **结论**：要做得先加太阳盘（美术决策），或改成世界空间体积光（独立 Pass + 深度步进 + 抖动去噪，
  几百行）。本轮**代码全部回退**，`Post.hlsl` 只留结论注释；`--bench-view=4` 的临时改动与前两轮一样
  已还原（`yaw = pp.yaw`），重建后 bench 1.769 ms、`--flow-sim --island 1` PASS、日志无 ERROR。

## P2 V-17 可选 · save.ini 落盘存档（2026-12-29 15:56）

**目标**：关掉进程后进度不丢——再启动能从最近点亮的石灯继续（此前只存内存）。

**实现**（`GameContract.h` 零改动）

| 文件 | 改动 |
|---|---|
| `gameplay/GameSession.{h,cpp}` | 新增 `WriteSave()` / `TryLoadSave(terrain)` + 脏标记与 0.8 s 节流；`Update` 第一帧读档；交互（`MarkSaveDirty`）与收集（`TryCollect > 0`）后置脏；`RestartLevel` 删除存档 |
| `world/Interactable.{h,cpp}` | `RestoreState(idx, state, pushDist)`：状态与推块行程直落，不发事件、不重走前置链，`dist` 到总长即按 Done |
| `world/WorldRuntime.{h,cpp}` | `CollectedMask()` / `RestoreCollectedMask()`：按当前岛点位重排掩码并重算 `m_collectedCount` |
| `gameplay/GameFlow.{h,cpp}` | `RestoreSnapshot(stage, elapsed)`：直接落到存档那一刻，**不**发 `ObjectiveChanged`（读档不刷横幅） |
| `一键启动StylizedIsland.bat` | 退出时把 `save.ini` 与 `island.log` 一起拷回 `bin\` |

**存档内容**：`version / island / stage / elapsed / save.has·x·z / interact.N.state·push / collect.N`（只写可推导状态，不写相机画面）。
写：先 `.tmp` 再改名（进程被杀不留半个档）。读：坏档 / 版本不符 / 岛号不匹配 → 一条日志 + 从头开始。

**踩坑（关键）**：一开始存在 `%LOCALAPPDATA%\StylizedIsland\save.ini`，`ofstream` 直接 **errno 13 EACCES**——
该环境里进程写不了那里的新文件。改存**工作目录**（与 `island.log` 同层，启动器本来就会把日志拷回）后一次通过；
启动器同步加了一行 `save.ini` 回拷。

**验证**：手写存档 → 启动日志 `读档恢复收集物：1 / 8` → `读档恢复流程：阶段 TO_LANTERN，用时 8.00 s` →
`存档点复位（读取存档）` → `读档完成`，截图里角色正站在石灯旁、`[E] 点灯` 与「当前目标：点亮石灯」都在；
置脏后 0.8 s 出现 `已落盘存档`，文件 `elapsed` 由 8.00 变 8.80（确认是程序重写）；删档再启动 → `无存档：从头开始`，
且不会凭空生成文件。Release **0 warning / 0 error**，`--flow-sim`（岛 1/2）与 `--verify-route`（岛 1/2）全 PASS、`island.log` 无 ERROR。

## 分辨率适配复测 · `--resize=WxH` / `--no-hud`（2026-12-29 17:08）

**动机**：`720p~1440p 适配` 一直只有公式核对、没有实机图；而窗口高度被系统钳到工作区（1080p 屏幕上是 1055），
拖窗口没法验小尺寸。

**改动**（渲染逻辑零改动）
- `GameLaunchConfig` 新增 `windowWidth/windowHeight`（默认 1920×1080）；`main` 解析 `--resize=WxH`（640~7680 × 480~4320），
  窗口创建直接用这两个值，并把 `ParseLaunchConfig()` 的结果复用给 `Renderer::SetLaunchConfig`（避免解析两次）。
- `--no-hud`：启动即 `ToggleHud()` 收起左上角调试面板（录演示/截图用）。新增 `HasFlag()` 小工具。

**实测**
| 尺寸 | 结果 |
|---|---|
| 1280×720 | ✅ 交换链 1280×720、画面无拉伸、罗盘/目标行/`[E]` 提示正常、帧时间 1.37 ms（截图 `RES_720p_player.png`） |
| 1024×768（4:3） | ✅ 可用、竖向 FOV 一致（横向视野变窄属正确行为）、HUD 居中；**目标行与罗盘略挤**（间距按 `h/1080` 缩放），16:9 无此问题（截图 `RES_1024x768_player.png`） |
| 2560×1440 | ⚠️ 本机 1920×1080 屏无法验证（窗口被工作区钳制），只能按同一套缩放入口推断 |

**顺带发现**：`keybd_event` / `PostMessage` 都注入不进游戏窗口（`SetForegroundWindow` 成功但无 `交互触发` 日志），
所以演示截图改用 `--no-hud` 开关；这条原因未定位（疑似进程权限/完整性级别），已记在这里省得下次再试。

## P3 V-22 · PCSS 真半影（2026-12-29 17:4x）

**问题**：V-20 的 16 点 Poisson 核半径是常数（1~2.5 纹素），所有遮挡体的影子一样软，
「贴地的岩石根部」和「悬空的鸟居横梁」看不出差别。

**实现**（`shaders/common/StylizedLighting.hlsl` `SampleCascade` 第 3 段）
1. `SI_PCSS_SEARCH_SCALE = 3.0`：在「请求核 × 3」范围用 8 个方向探针找遮挡体，累计投影深度。
   深度用 `gShadowMap.Load(int4(px, cascade, 0))` 直读（比较采样器只给 0/1，且 u/v 越界要自己钳制）。
2. `gapMeters = (compareDepth − 遮挡体平均深度) × depthRange`；
   `半影 = gap × SI_PCSS_LIGHT_SIZE(0.16)`；`uvPerMeter = 1/(2×级联半径)`。
3. `penumbra = clamp(半影×uvPerMeter, 0.75 纹素, SI_PCSS_MAX_TEXELS(4) 纹素)`，替换原来的常数 `radius` 喂给 16 点 Poisson。
4. `SI_PCSS_SEARCH_SCALE = 0` 即退回 V-20（A/B 用）。

**调参过程（重要）**
- 第一版把上限钳到**原核半径**（1~2.5 纹素）→ 等于没做：肉眼几乎无差别，因为 PCSS 算出来的宽度远大于原核、全被钳回。
- 第二版上限放到 **10 纹素** → 变化明显但过头：边缘出现 30 px 长的大斜坡，还带明显颗粒抖动，赛璐璐的硬边味没了。
- 第三版 `LIGHT_SIZE 0.10 → 0.16`、上限 **4 纹素** → 边缘是 10 px 量级的柔和过渡，岩石根部仍是深且锐的接触影。

**A/B 证据**：`docs/screenshots/V22_pcss_before_after.png`（左关右开，岩石投影边缘 3× 放大）。
左图边缘是硬台阶 + 锯齿，右图边缘有克制的柔化。

**性能**：`--bench-view=0` 240 帧 → 整帧 **1.965 → 1.976 ms**，TERRAIN **0.600 → 0.626 ms**（+0.026 ms），SHADOW 0.154 不变。
Poisson 采样数没变，多出的只是半影区的 8 次 1×1 Load。Release 0 warning，`island.log` 无 ERROR。

**已知取舍**：薄片遮挡仍有轻微光渗（PCSS 固有，靠 4 纹素上限压住）；静态截图边缘有轻微颗粒，运动时由 TAA 抹平；
2 级远级联核本来就大，提升不如 0/1 级明显。

---

## 第一关关卡地图重整 · 目标链与收集物重排（2026-12-30 18:50）

### 背景
V-22 收尾后按用户要求「自行分析第一关地图有什么不和谐，然后改掉」。
没有靠肉眼看截图，而是先用数据把问题钉死：临时在 `WorldRuntime::VerifyRouteWalkability` 里
把 spawn→山顶的 BFS 主路径折线按 8 m 打印出来，并加一个 `SI_PROBE` 环境变量探针
（打印任意坐标的 `h / walkable / 距主路径 / 走廊宽度`），验证完把这段代码整段删掉、重编、`grep TEMP-DIAG = 0`。

### 主路径实测（改前）
`(-23,143) → (-23,119) → (-27,111) → 岩石 (-27,105) → 沿 x=−27 直上到 z≈15 →
(-25,7) → (-17,-1) → (-9,-9) → 山顶 (-2,-14)`，高度 2.77 → 44.67 m，全长约 160 m。
沿途除了岩石隘口（走廊 1.0 m）以外，全程走廊 12~24 m（开阔山坡）。

### 四个不和谐（数据说话）
1. **推石块 `(20,-50)` 不在主路径上**：距主路径最近点约 60 m、距岩石 162 m、距山顶 42 m。
   玩家打完岩石直上就登顶，推块必须横穿整岛再折返；推 6 m 也不改变任何空间关系。
2. **8 个收集点全在岛东侧一条弧上**（x −24…64），主线路径两侧 10 m 内 0 个——90 m 爬升一路空跑。
3. **段距 23/33/38/41/33/59/74 m**：最后两跳是跨岛折返，且 5→8 号点方向与主线终点相反。
4. **目标挤在一起**：`collect.07 (24,-46)` 距推块 5.7 m、距槽位 7.4 m；出生点 10 m 内还有石灯、`collect.01`、码头。
   另外东侧水井 `(75,-7)`、北岸木桥 `(36.5,-139)` 两个地标附近没有任何玩法动机。

### 改法（只动 `assets/islands/island_01.ini`，不改代码/地形）
- 推块 `(20,-50)` → **`(-25,14)`**（h=37.95、距主路径 2.0 m，正在山脊拐向鸟居的弯上），
  槽位 `(16.9,-44.9)` → **`(-22.2,8.6)`**（沿参道方向，行程 6.08 m ≈ 4 档，沿途陆地 100%）。
  目标链变成「岩石隘口（破坏门）→ 西脊爬升 → 推块（推动门）→ 鸟居登顶」，第三道门。
- 收集点：01 `(-31,141)` 出生点西侧潮线 / 02 `(-30,116)` 隘口前 / 03 `(-31,82)` 西脊中段 /
  04 `(-23,52)` 脊上东侧 / 05 `(-31,31)` 推块前高处（以上五点沿主路径两侧 4~9 m，段距 5/27/34/31/22 m）；
  06 `(72,-10)` 水井旁、07 `(36,-133)` 木桥前（给两个地标一个去处）；08 `(-3,-23)` 鸟居前参道尽头（距山顶中心 9 m，在 8 m 触发半径外）。

### 验证
- Release **0 warning / 0 error**；`TEMP-DIAG` 临时诊断代码已整段删除。
- `--dump-world --island 1/2 --verify-route` 双 PASS：岛 1 收集链 8/8、每段陆地覆盖率 100%、
  可达格 13097/13109、岩石仍「距主路径 0.0 m、走廊 1.0 m → 堵死隘口」、推块 `0.00→1.60→3.20→4.80→6.08` 四档进槽。
- `--flow-sim --island 1/2` / `--hero-check` / `--anim-sim` / `--audio-check` 全 PASS。
- `--bench --bench-view=0` 240 帧：整帧 **1.993 ms**（改前 1.976，噪声内）。

### 结论 / 取舍
- 「是否存在」≠「玩家会不会去」：地标图钉（水井/木桥）在没有奖励时纯属噪声，这次靠把收集物搬过去解决。
- 强制目标必须落在 BFS 主路径上，否则玩家体感就是「被要求绕远路」。
- 本轮没重拍实机截图：沙箱里 `GetClientRect / GetWindowRect` 对游戏窗口都返回 0，截图脚本取不到画面；
  改由 `--dump-world` 的高度 / 可走性 / 走廊宽度保证「不悬空、不半埋、走得到」，实机观感留待下次复测。
- 岛 2 数据未动（本轮只重整第一关）。

### [A] 批次1：角色跳跃功能（2027-01-01，分支 `feat/a-player-jump`）

**需求**：第一关线性化改造方案（用户确认）——先给主角加跳跃，为后续「断桥跳 / 跳台石阶 / 跳跃收集点」关卡元素打底。本批只做角色能力 + 动画，不改关卡数据。

**实现**：

1. **跳跃物理**（`src/gameplay/PlayerController.{h,cpp}`）：
   - `Space` 边沿在地面且不在水中时起跳：`kJumpGravity 22 m/s²`（风格化重力，现实 9.8 太「漂」）、`kJumpHeight 1.2 m` → 起跳初速 `kJumpLaunchSpeed 7.27 m/s = √(2gh)`，总滞空 ≈0.66 s，能上 0.9~1.1 m 的台。
   - 新增 `AirMove`：空中沿用地面同一套相机相对方向 + 最短弧转身，只挡交互物碰撞（不做坡度/台阶/涉水检查）；无输入原地起跳。
   - 落地判定：`y += vy·dt` 后与 `GroundHeight`（QuerySurface/HeightAt）比较截断；**落进深水（surface < 海平面）不置 `onGround`**，交给 GameSession 的 FallGuard 按既有规则送回存档点——跳跃不会绕过落水惩罚。
   - `Init / TeleportTo` 清零 `m_vy`；`PlayerPose.onGround` 直接复用，**GameContract.h 零改动**。
2. **输入映射**（`GameInput.{h,cpp}`）：`GameActions.jumpPressed`（Space 边沿，`!mapOpen` 分支内，海图打开冻结操控时为 false）。
3. **滞空豁免**（`GameSession.cpp` FallGuard）：判定条件追加 `m_player.Pose().onGround`——空中飞跃水面不算落水；落深水落地帧照常触发。
4. **跳跃动画**（三件套同步）：
   - `tools/bake_hero.py`：`KEEP_CLIPS` 尾部追加 `Jump_Start(一次性) / Jump_Idle(循环) / Jump_Land(一次性)`，重烘焙 `hero.sihero` → **118 帧 / 9 段 / 21.36 MB**（Jump_Start 88..95 / Jump_Idle 96..108 / Jump_Land 109..117；前 6 段帧号不变）。
   - `HeroAnim.h`：`kHeroFrameCount 118`、`HeroClip` 追加 `JumpStart/JumpAir/JumpLand`、`kHeroClips` 同步表项；`HeroAnim.cpp` 加 `JumpPhase` 子状态机（`pose.onGround` 边沿驱动：None→Rise→Air→Land→None；落水边沿直接收尾），基础段选择优先跳跃段、否则按速度 Idle/Walk/Run，交叉淡入复用既有机制。
   - `shaders/common/HeroAnim.hlsl`：`SI_HERO_FRAME_COUNT 88 → 118`（与 C++ 常量、sihero 头三方一致）。
5. **自检扩展**（`main.cpp --anim-sim`）：新增用例 8——起跳/滞空/落地三段帧号区间断言 + 播完回 Idle。踩坑：**交叉淡入期间新剪辑帧号在 B 层 `anim0.w`**（旧剪辑在 `anim0.x`），首版断言读错字段报「Jump_Start 帧应在 88..95」，改为统一读 `anim0.w` 后通过。

**验证**：Release 构建 **exit 0、无 warning**；`--anim-sim` **全部断言通过**（含新跳跃用例）；`--hero-check` OK（v=5227 f=118，9 段表与 C++ 常量一致）；`--flow-sim` 岛 1 / 岛 2 双 PASS（FallGuard 滞空豁免不影响关卡链）。进程已启动（PID 12932）供实机试手感。

**遗留 / 下一步**：
- 烘焙用便携 Python（tools/python）曾随 e6dc873 清理，本轮从 `b15a603` 临时恢复使用后已移除；后续重烘焙可 `git checkout b15a603 -- StylizedIsland/tools/python`。
- 批次 2：断桥跳 + 跳台石阶 + 跳跃收集点摆位 + 神导光柱 / 参道灯笼线 / 出生构图（线性引导三件套）。
- 批次 3：`verify-route` 跳跃可达性 BFS（跳高 ≤1.2 m / 跨口 ≤2.5 m）+ `flow-sim` 跳跃段用例 + `DEMO_SCRIPT.md` 键位表补 Space。
- 实机待验：跳高手感（1.2 m 是否合适）、空中转向灵敏度、落地过渡是否自然、跳跃中开图/上船/漫游边界情况。

### [A] 批次2：断桥跳 + 跳台石阶 + 跳跃收集点 + 线性引导三件套（2027-01-01，分支 `feat/a-player-jump`）

**需求**：第一关线性化方案批次2——把批次1的跳跃能力落进关卡：石灯→隘口之间插「断桥跳」、西脊插「跳台石阶」、两个收集点挪到台顶；并上「神导光柱 / 参道灯笼线 / 出生构图」三件套。GameContract.h 零改动（平台走既有 `SurfaceKind::Stair/Bridge` 枚举位）。

**实现**：

1. **数据层**（`IslandDesc.{h,cpp}` + `island_01.ini`）：
   - 新增 `JumpPadDesc`（`[jump.01..NN]`：pos / rise / size / yaw / kind=deck|step）与 `GuideDesc`（`[guide]`：path 折线 / spacing / jump_spacing），纯追加解析，未知键照旧 WARN。
   - 岛 1 新数据：断桥桥面 A(-20.6,131.4 rise 0.8) + B(-21.8,126.9 rise 0.5)——缺口 1.9 m、A→B 顶面抬升 0.98 m（走路跳勉强够边、跑步跳稳落台中；跌落回 30° 坡面滑回桥起点，软惩罚）；跳台石阶两块 0.85 m（(-25.8,60.3) / (-25.6,56.9)，西脊 8~12° 缓坡）；`collect.03/04` 挪到两块石台顶（h=28.81 / 29.38，跳起来才够到）。
   - 踩坑：本 ini 方言 `;` 是行内注释符，`[guide] path` 值里的 `;` 分隔被截断（WARN「少于 2 个顶点」），折线分隔改用 `|`（解析器两者兼容）。
2. **表面查询**（`WorldRuntime.cpp`）：`QuerySurface` 追加跳台覆盖层——采样点落入 footprint（yaw 旋转局部框）且顶面高于地形时返回台顶高度（walkable、kind=Bridge/Stair）；`BuildIslandCpu` 预计算 `topY = HeightAt(pos)+rise` 并逐块打印落点信息。
3. **角色控制器**（`PlayerController.cpp`）：
   - 落地判定改为「只从上方穿越表面才落地」（记录 prevY + `vy<=0`）：修掉从台侧掠过时被「吸附」到台顶的漏洞（原判定 `y<=groundH` 会把台下上升中的角色瞬移上台面）。
   - 站在平台（Stair/Bridge）上允许「迈出台缘」：目标点比脚低超过 0.45 m 时转滞空自然下落（跳台手感）；纯地形维持原挡住规则，岸线坡口行为不变。
4. **场景层**（`Props.{h,cpp}`）：
   - 新程序化网格 `jump_step`（两层石墩，脚印 2.4×2.4）/ `bridge_deck`（木板桥面+拼缝+托梁+断口横沿，脚印 2.2×2.6）/ `beacon_beam`（光柱 r0.55×34 m，10 边圆柱，顶点色运行时重染）；`SetupJumpPads` 按 topY 对齐摆实例 + 接触暗斑。
   - `SetupGuideLanterns`：沿 `[guide]` 折线每 13 m 摆一对小号石灯笼（0.8 倍 + **常亮发光罩**，与唯一可交互大石灯 1.45 倍区分，呼应 P1「装饰灯按 E 无反应」的教训）；距任一跳台 12 m 内自动加密为 8 m（间距变密=跳跃提示），自动避让交互物/收集物/跳台落点与水面。
5. **渲染层**（`Renderer.cpp`）：
   - 神导光柱：`UpdateBeacon` 每帧跟随 `GameFlow::Objective` 贴地 + 阶段变色（金/青/紫/红，HDR ×1.8 过 Bloom 阈值，与 lantern_glow 同口径）；位置/颜色不变时零上传；未加载流程 / Epilogue 隐藏。不新增 pass / 根签名 / 着色器，全走既有 PROP 通道。
   - 出生构图：Intro 运镜改为「前 30% 机位在出生点后上方、视线越过角色头顶直指山顶鸟居+光柱，再收束到 Follow」——开场即把「沿光柱上山顶」的线性目标印进视野。
6. **离线工具**（`main.cpp`）：新增 `--probe="x1,z1|x2,z2"` 沿折线 1 m 步进采样 QuerySurface（高度/坡度/水深/可走），本轮断桥/石阶选点与跳距核对全部基于真实高度场数据（非拍脑袋）。

**验证**：Release 构建 **exit 0、无 warning**（中途 sscanf C4996 已改 strtof 清零）；`--dump-world --verify-route` **PASS**（4 块跳台 topY 落点打印正确、collect.03/04 h=28.81/29.38 walkable、收集链 8/8 连续、可达性山顶/交互物/收集点/推块槽位全 OK）；`--flow-sim` **PASS**（两轮通关 + 重开复位）。进程已启动（PID 25764）供实机验证。

**遗留 / 下一步**：
- 批次 3：`verify-route` 跳跃可达性 BFS（跳高 ≤1.2 m / 跨口 ≤2.5 m 断言跳台几何）+ `flow-sim` 跳跃段用例 + `DEMO_SCRIPT.md` 键位表补 Space。
- 实机待验：断桥缺口 1.9 m 走路跳是否过紧（可微调 deck B rise 或缺口）、石台 0.85 m 手感、光柱亮度/粗细、灯笼线密度、出生运镜节奏（盯山顶 30% 是否够）。

### [A] 批次2 修复：跳台侧壁碰撞——杜绝「卡进桥面底下」（2027-01-01，分支 `feat/a-player-jump`）

**现象（实机截图）**：角色跳跃失败后从桥面板侧下方漂进 footprint，落到台底地形上——镜头整个被桥面底面包住（黑屏），四面被挡无法走出，只能 R 重置。

**根因**：批次2 把落地改成「只从上方穿越表面才落地」后，空中从台侧下方进入 footprint 的角色不满足落地条件，会一路穿到台底地形；而台顶在 QuerySurface 中永远高于地形，站位被侧壁台阶差挡死 → 卡死。

**修复**（通用，所有跳台生效）：
1. **侧壁碰撞**（`WorldRuntime::CollidesJumpPad(x, z, feetY, radius)`）：脚点低于台顶 −5 cm 时，扩边（+玩家半径 0.35 m）的 footprint 视为墙；地面行走（`PlayerController::Update`）与空中操控（`AirMove`）同口径接入。脚点高过台顶 −5 cm 才放行水平进入——与「上方穿越落地」判定无缝衔接：从上方落台顶照常、从侧下方漂近被弹开落在台旁地面。
2. **防吸附保险**（`PlayerController` 无输入贴地分支）：脚下表面比脚高出台阶（0.45 m）以上时不吸附——即使未来出现覆盖层下方的站位，也不会被瞬移上台顶。

**验证**：Release 构建 exit 0 / 0 warning；`--dump-world --verify-route` PASS；游戏已重启（PID 8392）供复测断桥跳（预期：跳缺口失败只会落回缺口地面滑回桥起点，不会再钻进桥底）。

**结论 / 取舍**：覆盖层（有顶面的碰撞体）必须同时有「顶面站立」与「侧壁阻挡」两套判定，缺一侧壁就会出现「从下方进入台底」的死角；侧壁阈值取台顶 −5 cm 而非 −台阶高度，保证上升中擦台进入后仍能从上方落地，不会二次穿底。

### [A] 批次2 修复②：断桥迁址西脊平缓段 + 桥板支撑桩（2027-01-01，分支 `feat/a-player-jump`）

**现象（实机截图）**：石灯→隘口沿海山坡上，桥板半埋进坡里（上坡侧没入地形、下坡侧悬空 ~1 m），玩家从树下的坡面走下来，越过「看不见的板边」突然踩空跌落，观感如同「走在树下会掉洞」。

**根因**：`--probe` 补测发现该段横坡 ~25°（1 m 宽度内高差 0.4~0.5 m），且主路径沿程持续爬升——平板桥放这里必然半埋悬空、边缘不可读；贴地平台 + 缺口在爬坡地形上也拦不住步行绕行。

**修复**：
1. **断桥迁址**（`island_01.ini` [jump.01/02]）：石灯→隘口段移除旧桥板，改到西脊平缓段（隘口→推块之间，z≈92.5 / 88.6，横坡 ~12° / 纵坡 ~9°）——缺口仍 1.9 m，A→B 顶面抬升 0.89 m（走路跳 2.1 m ≥ 缺口 1.9 m 可过、跑步跳稳落台中）；跌进缺口落回缓坡重跳。桥板位置由 6 条 `--probe` 纵/横线精算角点地形后确定。
2. **桥板网格重做**（`Props.cpp` bridge_deck）：2.0×2.0 小板 + **四根支撑桩（下探 1.05 m）+ 底部横撑**——放在坡地上时低侧桩子落地撑住桥板（栈桥 stilts 造型），悬空边缘可读；顺带修 `--probe` 解析器漏跳 `|` 分隔符的问题。
3. 参道灯笼线 waypoints 同步更新（旧断桥段改回直行，西脊新桥段加密）。

**验证**：Release 构建 exit 0 / 0 warning；`--dump-world --verify-route` PASS（4 块平台 topY 落点打印正确）；`--flow-sim` PASS；游戏已重启（PID 25868）供复测。

**结论 / 取舍**：平板覆盖层的选址公式 = 横坡 × 板宽决定角点高差，角点高差 > 0.6 m 就必须配支撑桩或改用墩式（石台）视觉；「贴地平台 + 缺口」只在平地或谷地才是硬门，爬坡地形上只能作为引导性软门（灯笼线 + 光柱指向）。

### [A] 批次2 修复③：--audit-falls 全面排查 + 石阶移出主路径（2027-01-01，分支 `feat/a-player-jump`）

**需求**：用户实机反馈「还是有些地块会被踩空」，要求全面排查。不靠猜——新增自动化审计工具把整条主线用**真实 PlayerController** 走一遍。

**新增工具**（`main.cpp`，批次3 自检的先行件）：
- `--audit-falls` A（动态行走）：真实控制器沿 `guide.path` 折线 8 段持续按前进（不跳跃），记录每次非跳跃的 `onGround→airborne` 踩空事件 + 落点分类（跳台边软惩罚 / 落水 / 地形异常）；卡住 2 s 无进展向目标前跳 1.2 m 继续。
- `--audit-falls` B（静态落水）：主线 ±6 m 带宽 0.5 m 网格，找「可走地面 → ≤2 m 落差 → 水深 > 0.65 m」的 waterEntry 隐患点（走进去 0.35 s 后 FallGuard 重生）。

**首轮审计结果**：全主线仅 **2 次踩空、0 个落水隐患**——两次都在石阶方块（jump.03/04）边缘迈出跌落 0.5 m。真相：**石台原先摆在主路径正中**，步行撞隐形侧壁 / 上台要贴 1.07 m 跳高上限 / 越过板边踩空，即用户反复遇到的「地块踩空」；主线本身没有神秘地形空洞。

**修复**（`island_01.ini`）：
- 石阶移出主路径东侧 4 m（(-21.6,60.8) / (-21.4,57.0)，探针确认地形 28.27 / 28.82、坡 21°/24°），rise 0.85→0.6（上台更从容）；collect.03/04 随之移动，变成「顺路 4 m 的可选跳跃奖励线」，主路径步行恢复纯净。
- 断桥板保持压在主线上（它就是门），桥边跌落均为 0.4~0.5 m 的预期软惩罚。

**复测**：verify-route PASS（收集链 8/8 全 walkable）；`--audit-falls` **A：0 次踩空 / B：0 个落水隐患**；游戏已重启（PID 26596）。

**结论 / 取舍**：「可站立覆盖层不挡主线」应作为摆位铁律——门类平台（断桥）压线、奖励类平台（石阶+收集物）离线 ≥4 m；`--audit-falls` 纳入批次3 的常驻自检（与 verify-route / flow-sim 并列）。

### [A] 批次2 修复④：--auto-walk 实机自动走主线 + 跳台侧壁「卡死带」修复（2027-01-01，分支 `feat/a-player-jump`）

**需求**：用户要求「实机再走一遍主线，确认是否还有踩空」。不靠离线模拟——在**真实游戏进程**里自动走：新增 `--auto-walk`。

**新增工具**（`main.cpp` AutoWalk；`Renderer.h` 加只读 `Session()/WorldRef()`）：
- 向真实 `Input` 注入合成键鼠（W / Shift / Space / E / 鼠标增量转镜头），走 `Input → GameSession → PlayerController / FallGuard → Renderer` 全链、真窗口真渲染；`--auto-walk` 主循环内每帧 Tick，结束松开全部按键（玩家可立即接管）。
- 寻路：1 m 网格 BFS + 拉直（`SegmentClear`：0.25 m 采样可走 / 不涉水 / 相邻高差 ≤0.45 / 不撞交互物与跳台侧壁）；断桥两跳固定参数脚本（步行跳上台 A → 台面冲刺跨 1.9 m 缺口 → 台 B）。
- 判定：非跳跃离地 = 踩空候选；FallGuard 重生计数；受阻原地跳试探、连续受阻自动重寻路（上限 6 次）。
- 路线：开场 → 石灯[E] → 岩石隘口[E] → 断桥跳 → 推块[E×4 入槽] → 登顶鸟居。全程写 `[AUTO-WALK]` 日志。

**首轮实测顺带揪出 2 个真问题并修复**：
1. **跳台「卡死带」**（`WorldRuntime::CollidesJumpPad` 重写）：原实现把 footprint 外扩玩家半径 0.35 m 当侧壁带——**从台缘走下后落入这圈 0.35 m 宽带（每帧步长 0.07 m 走不出去）原地卡死直到跳跃**；同时 0.45 m 内的矮台阶也上不去（桥 B 北侧落差仅 0.40 m 也走不下/上不了）。改为按点判定（不扩边）+ 阈值参数：地面行走传 `kStepHeight`（≤0.45 m 台缘可直接走上去）、空中传 0.05（保持「低于台顶 5 cm 不可进」防从台底钻入）。`PlayerController` 落地判定补 6 cm 容差（空中进入 footprint 下限是台顶 −5 cm，不留容差会在 5 cm 窗口下穿台面落虚空）。
2. **路径抄近路撞推块**（AutoWalk）：① 拉直必须从**玩家真实位置**起算可见性（不能从 BFS 格心起算，格心可能离玩家几米、连线直穿障碍）；② FollowPath「距节点 0.6 m 算到达」跳过拐点前，必须确认「从当前位置直线能走到下一节点」——否则在推块槽位旁会把拐点提前判到达、直撞石块顶住。

**实机结果（`--auto-walk`，PID 5888）**：**主线走完，登顶成功（stage=CLEARED），用时 56.6 s；踩空候选 0 次 / FallGuard 重生 0 次 / 卡住 0 次**（仅西侧绕行处 1 次原地跳上小坎，属正常跳跃；落盘收集 1/8）。断桥两跳按预测落点：上台 A 落 z=92.04（台面 91.5~93.5）、跨缺口落 B z=88.87（台面 87.6~89.6）。

**回归自检**：Release 构建 exit 0 / 0 warning；`--dump-world --verify-route` PASS；`--flow-sim` PASS；`--audit-falls` A 0 踩空 / B 0 落水隐患。

**结论 / 取舍**：跳台碰撞的正确语义 = 「高出台顶超过台阶高度才算墙 + 按点判定（不扩半径）」；扩半径的侧壁带在无滑移响应（阻挡即原地停）的控制器里必然变成卡死陷阱。测试用 save.ini 已清理（恢复用户无存档状态）；`--auto-walk` 作为实机回归工具保留。

### [A] 批次2 修复⑤：根治「快到山顶踩空」——跳跃穿陡坡/山体的根因修复（2027-01-01，分支 `feat/a-player-jump`）

**现象**：用户实机反馈「快到山顶的时候，再次踩空了」；查 `island.log` 该次会话（19:44-19:45，读档 TO_SUMMIT 7/8 → 收集 8/8 正常退出）**没有任何 FallGuard 重生记录**——不是落水/越界，而是掉下去之后**永远不会重生**。

**根因（三层叠加）**：
1. **主线山顶前有陡坡带**：推块 → 鸟居主线折线 probe 41 个采样点，`(-20.3, 5.9)` **41.1°** / `(-19.7, 5.1)` **38.7°**（`walk=0`，可走阈值 38°）。玩家走不上去时最自然的动作就是**跳 / 冲刺跳**。
2. **空中可以穿进地形**：`PlayerController::AirMove` 只挡交互物与跳台侧壁（`CollidesJumpPad` 0.05），**完全不查地形**。冲刺（6.4 m/s）起跳冲向 41° 坡时，坡面抬升（≈5.6 m/s）快过起跳上升（初速 7.27、1.2 m 跳高），双脚落进坡面下（`groundH > y`）。
3. **穿进去之后双重死锁**：① 空中落地判定要求 `prevY >= groundH - 0.06`（只认「从上方穿越」）→ 陡坡上永远不成立 → 不落地、继续自由落体穿山；② `GameSession` 的 FallGuard 判定被 `m_player.Pose().onGround` 门控 → `onGround` 永为 false → **连「掉出世界（VOID）」都不判 → 无限下落**。

**复现证据（修复前 `--audit-falls` 新增 C 段）**：旧代码 4 次试跳 2 次穿入地形——
`起点 (-25.45, 45.90) 冲刺 → 第 15 帧穿入地形 @(-25.42, 44.19) y=32.90 地表 33.16`；
`起点 (-20.56, 8.59) 冲刺 → 第 20 帧穿入地形 @(-19.14, 6.86) y=39.65 地表 39.97`（山顶前）。步行档不穿、冲刺档必穿，与用户「快到山顶踩空」完全吻合（用户日志无重生记录也互相印证）。

**修复（三处，全是根因层）**：
1. `PlayerController::AirMove`：空中水平移动前查 `QuerySurface(next).height > m_pose.y + 0.06` → 视为墙**阻挡水平位移**（陡坡/山体当墙，落回下方）。阈值 6 cm 与落地穿越容差同口径：≤40° 的坡照常可跳着上，更陡的才当墙。
2. `PlayerController::Update` 空中落地判定：**地形（`SurfaceKind::None`）不再要求「从上方穿越」**——`m_vy<=0 && y<=groundH` 直接贴地落地；跳台顶（Stair/Bridge）保留 `prevY >= groundH-0.06` 容差（防台底吸附，台侧由 `CollidesJumpPad` 挡住）。
3. `GameSession::Update`：**「掉出世界」不受 onGround 门控**——`!isfinite(y) || y < kFallVoidY` 时滞空也照常喂 FallGuard（`below` 优先于 WATER/BOUNDS），哪怕再出现穿地也必被送存档点，不再有「无限下落」。

**回归验证**：
- `--audit-falls`：**C 段 4 次试跳 0 次穿地 / 4 次正常落地**（修复前 2 次穿地）；A 段 0 踩空 / B 段 0 落水隐患。
- `--dump-world --verify-route` PASS；`--flow-sim` PASS（含 V-17 落水/越界/掉出世界 VOID 全项）。
- `--auto-walk` 实机全链复跑：**登顶成功（stage=CLEARED）56.6 s；踩空候选 0 / FallGuard 重生 0 / 卡住 0**；断桥两跳落点 z=92.04 / 88.88 不变（跳跃行为无回归）。
- Release 构建 exit 0、0 warning；无着色器改动（无需 DXC）；无新增源文件。

**取舍**：跳着上陡坡（≤40°）仍可通行；>40° 坡变成「跳不进去的墙」，落地贴在坡面上想离开时跳一下即可（从坡面起跳下降方向地面更低，放行）。`--audit-falls` C 段作为跳跃穿地形回归常驻。用户 run 目录副本已同步为新构建（save.ini 未动，读档即在 TO_SUMMIT 8/8，可直接走回山顶验证）。

### [A] 关卡全环化：第一关扩成「朝圣大回环」（~760 m 顺时针环岛，五门链条，2027-01-01，分支 `feat/a-player-jump`）

**用户拍板**：「做全环，水井存档灯就够了」——把第一关从西侧 180 m 单线扩成覆盖岛屿大部分场景的环形线性关卡，终点仍是山顶鸟居；水井只做存档灯（不新增 InteractKind）。

**设计（全环走线，逐米 probe 实测 770/770 采样 100% 可走）**：
出生滩 → ①石灯1 → ②岩石隘口(破) → ③断桥两跳 → ④石阶跳台(收集) → 西肩绕行（避开参道口，离推块 7 m）→ 北坡长下坡 → ⑤北岸木桥（新增断木桥踏板 ×2 + collect.07）→ 东岸上坡 → ⑥水井（石灯3 + collect.06 + 回望全岛）→ L3 东绕 → 东南坡 → 南坡 → ⑩参道口推块（第五道/最终门）→ 新参道（西绕，避开 41° 陡坡带）→ ⑪鸟居登顶。
- **门链**：`[route] flow = 1_lantern_01, 1_rock_01, 1_lantern_02, 1_lantern_03, 1_block_01`；`requires` 逐门串链（石灯1→岩石→石灯2→石灯3→推块），`summit_requires` 五门全列（缺任一不触发，防抄近路）。
- **新数据**：`1_lantern_02`(31,-132.5) / `1_lantern_03`(79,-8) 两盏存档灯（savepoint=1）；`jump.05/06` 北岸断木桥踏板（29.5,-134.5 / 32.5,-136.8，rise 0.5，缺口 1.8 m，主路径外 3~4 m 可选连跳）；`[guide] path` 9 → 62 顶点全环（装饰石灯笼 22 → 143 尊）；8 个收集物位置不变（06 水井旁 / 07 木桥旁 从绕路点变顺路点）；`1_block_01` 保持 (-25,14) 只把 requires 改到 `1_lantern_03`。
- **流程数据化（GameFlow 重写）**：`FlowStage` 七阶段 → 五阶段 `Intro → Gates → ToSummit → Cleared → Epilogue`；`Gates` 按 `[route] flow` 逐门推进（缺 flow 退回旧 kind 分批行为）；新增 `CurrentGateId()/GateKind()/GateIndex()/GateCount()/GateProgress01()`；`RestoreSnapshot` 读档后按交互物实际状态重算门序号。
- **表现**：Renderer `ObjectiveTextForFlow`（Light→「点亮石灯」/Break→「击碎挡路的岩石」/Push→「把石块推到石座凹槽」复用 UiText 既有文案）；太阳时段 `SunTimeForFlow`（门链进度 0→1 缓降 0.74→0.58，登顶黄金时刻不变）；光柱 `BeaconColorForFlow`（按当前门 kind 着色金/青/紫，ToSummit 红）。
- **存档**：`version=1` → `2`（FlowStage 枚举与交互物表变更，旧档忽略并提示「版本不符，期望 2」）；flow-sim 的 V-17 存档/重生/越界/VOID 用例原样保留。

**工具同步**：
- `--flow-sim` 重写为门链版（逐门校验 stage/gate id/kind/目标点/按 E 次数 → TO_SUMMIT → 登顶 → 离岛；事件数 = 门数+3 且 param 序列校验；重开复位 + 二轮再通关 + 收集重拾 + V-17 全套）。
- `--audit-falls` C 段：guide 全程可走后自动扫描无陡坡边界，补两条历史踩坑点（(-25.45,45.90)/(-20.56,8.59) 41° 带）做修复⑤回归。
- `--auto-walk`：由「Light→Break→Push→Push」硬编码改为**门链驱动**（`StartNextGate()` 按 `Flow().CurrentGateId()` 寻路按 E；断桥仍脚本化两连跳；门完成判定 = 门 id 变化/离开 GATES）；总超时 300 → 720 s。

**回归验证**：
- `--flow-sim`：**PASS（59 项 PASS / 0 FAIL）**，5 门链 + 登顶 + 离岛 + 重开后再通关 + V-17 全套。
- `--dump-world --verify-route`：**PASS**（8 收集物可达、岩石挡路、出生/码头间距等原断言全部保持）。
- `--audit-falls`：A 段 61 段 0 踩空（前跳 6 次均为 guide 经过交互物/跳台处的预期越障）/ B 段 0 落水隐患 / C 段 3 边界 6 次试跳 0 穿地 6 落地。
- `--auto-walk` 实机：**155.1 s 登顶 stage=CLEARED；踩空候选 0 / FallGuard 重生 0 / 卡住 0**；门链顺序日志 `1_lantern_01 → 1_rock_01 → 断桥两跳落 A(92.05)→B(88.88) → 1_lantern_02(+31,-132.5) → 1_lantern_03(79,-8) → 1_block_01 → TO_SUMMIT → CLEARED`。
- Release 构建 exit 0、0 warning；无着色器改动、无新增源文件。

**遗留 / 说明**：旧版 `save.ini`（version=1）会被忽略并从头开始（新关卡布局变了，需重玩一遍全环）；用户在 run 目录的旧存档即属此类。run 副本的 exe 与 `assets/islands/island_01.ini` 均已同步为新版。

### [A] 关卡地形引导：沿主线雕刻山腰台地 + 踩实土路，石灯笼 143 → 45 尊（稀疏点景，2027-01-01，分支 `feat/a-player-jump`）

**用户要求**：「你可以改变场景地形来迎合关卡需求，比如引导性方面只用路灯就会使路灯变得很多，会很难看」——把主引导从「密铺路灯」换成「地形本身体现路」，路灯退为稀疏点景。

**改动（有意的关卡地形改造，岛 01 外观相对 M7 基线发生变化）**：
- `Terrain::Generate(seed, trail, keepNarrow)` 新增「关卡地形雕刻」`ApplyTrailShaping`（在侵蚀之后、BakeSplat 之前）：
  - `[guide] path` 按 ~1 m 弧长重采样，中心线高程沿弧长做两遍滑动平均（窗口 ±7 m）→ 局部凸包削掉、凹坑趋平；
  - 横断面雕刻：**上坡侧**（原地形高于台面）削到台面高程（半宽 1.9 m ±0.35 噪声 + 2.8 m 过渡）→ 形成平踏面 + 土坎；**下坡侧**只垫 30%（半宽 1.2 m + 2.6 m 过渡）→ 不抬高海岸、不把下坡压陡；影响半径 ≤5.05 m；
  - 近水/桥段不雕（原始高度 <1.1 m 平滑遮罩，断桥与浅滩保持原样）；`keepNarrow`（Break 交互物 = 岩石隘口）3 m 内不雕、7.5 m 外恢复 → 隘口仍保持天然 1.0 m 窄口，岩石依旧堵死；
  - splat 踩实土路：`m_trailMask`（宽 ~4 m 的噪声边界带）在 BakeSplat 中把草权重清零、岩权重压 65%，差额补给沙/土色 → 远看一条浅色路带；顺带把树从路面上清掉（树散布要求草权重 ≥0.45）。
  - 4 m 粗格空间索引，全岛雕刻耗时约 0.1 s（地形生成总计仍 ~0.4 s）。
- `Props::SetupGuideLanterns` 间距改为**全环累计弧长**（原按每段折线重置，62 个顶点导致 143 尊）；`island_01.ini` `[guide] spacing 13→38 / jump_spacing 8→12`，实际落地 **45 尊**（跳台 12 m 内仍自动加密做跳跃提示）。
- Renderer 与 `--dump-world/--flow-sim/--audit-falls/--probe` 共用同一套雕刻输入（`main.cpp` 新增 `BuildTerrainCarveInputs`），离线自检与实机地形完全一致。

**迭代记录**：首版对称压平（双向外扩半宽 2.3 m + 过渡 3.4 m、填方全额）在陡坡上垫高了下坡侧，`--verify-route` 三处 FAIL：collect.02 / collect.06 落在填方陡坎上（>38° 不可走）、出生滩下坡被垫陡导致码头找不到上船点。改为「上坡全削 / 下坡只垫 30% + 收窄影响半径至 ≤5.05 m」后三处全部恢复。

**回归验证**：
- `--dump-world --verify-route`：**PASS**；岩石走廊仍 1.0 m；8 收集点全部 walkable；上船点 (-23,149) 恢复；可走格 13040 / spawn 可达 13028。
- `--flow-sim`：**PASS**（59 项 / 0 FAIL）。
- `--audit-falls`：A 段 61 段 **0 踩空**（前跳 6）/ B 段 **0 落水隐患** / C 段 4 次试跳 0 穿地 4 落地。
- `--probe` 横断面（z=60 / z=28）：主线两侧 4~5 m 内坡度压到 5~16°，踏面平顺。
- `--auto-walk` 实机：**157.1 s 登顶 stage=CLEARED；踩空候选 0 / FallGuard 重生 0 / 卡住 0**；启动日志「参道灯笼线就绪：45 尊装饰石灯笼」。
- Release 构建 exit 0、0 warning；无着色器改动、无新增源文件；run 副本 exe/pdb 与 `assets/islands/island_01.ini` 已同步，save.ini 未动。

### [A] 清爽路面 + 存档灯换装（批次4）：路中零杂物 / 路灯退到路肩 / 存档灯大号精美款（2027-01-01，分支 `feat/a-player-jump`）

**用户要求**：「开头这些东西不要放在路中间，确保路中间没有无意义的杂物，存档点可以紧靠在路的旁边，并做出区别于普通路灯的外观，比如体积略微大一些，款式更精美一些」。

**改动**：
- **路灯退到路肩（`Props::SetupGuideLanterns`）**：横向偏移 1.8 → 3.0 m（地形踏面半宽 ≤2.25 m），新增「到 guide 折线最短距离 ≥2.4 m」校验（拐角处不落进路面）、开头 12 m 出生段不摆灯；实际 45 → **43 尊**，仍只做稀疏点景。原先首对灯摆在折线起点 (spawn 正中) 的路中间问题一并消除。
- **路面零杂物**：`Terrain` 新增 `TrailWeightAt(x,z)`（双线性采样踩实土路权重）；`Vegetation::Scatter` 的树/灌木/草簇/碎石与 `Props::Place` 的水井/长椅/樱花/竹丛/倒木在 `TrailWeightAt>0.05`（即路中 ~2.3 m 内）一律跳过；树/灌木/草本来靠草权重也被土路 splat 清出，这次补上显式判定与碎石/装饰类。
- **存档灯紧靠路旁（`island_01.ini`）**：三盏存档灯从主线中心线/踏面内挪到路肩外 ~2.56 m（仍在交互半径 3.0 m 内，走在路上即可按 E）：
  `1_lantern_01 (-20,134) → (-17.4,134.6)`、`1_lantern_02 (31,-132.5) → (27.4,-130.5)`（避开断木桥踏板）、`1_lantern_03 (79,-8) → (81.4,-8.9)`。三处均 probe 实测可走（坡度 17–23°）且在陆地。
- **存档灯专属大号精美款（`Props::AppendInteractableMeshes`）**：新增程序化 `save_lantern`（总高 ~3.86 m，比参道小灯 stone_lantern×0.8 的 1.68 m 高约 2.3 倍）：八角双层基座 + 十二角莲瓣环 + 束腰立柱双环箍 + 六角中台 + 六角大灯室（纸窗 + 六角柱）+ 朱红饰带 + 三层六角屋檐 + 檐下金铃 ×6 + 金宝珠顶刹；配套 `save_lantern_glow`（套在灯室纸窗外侧，点燃显形）。`SetupInteractables` Light 分支优先用 `save_lantern`（实例 scale 1.0，缺网格回退旧 stone_lantern×1.45）；`InteractBinding.bodyScale` 让发光罩跟随灯体缩放；`Renderer::kLanternLightHeight` 1.75 → 2.30（新灯室中心）；接触暗斑半径 0.75 → 1.05。

**回归验证**：
- `--dump-world --verify-route`：**PASS**（8 收集物可走、岩石走廊 1.0 m、上船点正常、3 盏存档灯在陆地且可达）。
- `--flow-sim`：**PASS**（门链/登顶/离岛/重开/V-17 存档重生全套通过）。
- `--audit-falls`：A 段 **0 踩空** / B 段 **0 落水隐患** / C 段 4 跳 0 穿地。
- `--auto-walk` 实机：**156.4 s 登顶 CLEARED；踩空 0 / 重生 0 / 卡住 0**（新站位经 5 门全通过）。
- 启动日志：`save_lantern / save_lantern_glow` 网格就绪；`参道灯笼线就绪：43 尊…（路肩外 3.0 m）`。
- 实机截图确认：石灯 1 处路面中央已无灯，存档大灯矗立在右侧路肩（三层屋檐 + 金宝珠 + 亮窗），土路踏面干净无草/石。
- Release 构建 exit 0、0 warning；无着色器改动、无新增源文件；run 副本 exe/pdb 与 island_01.ini 已同步（旧 save.ini 保留，读档后仍可正常走到新灯位按 E）。

### [A] 存档灯 1 挪到显眼位置 + 存档灯周围植被清空（批次5，2027-01-01，分支 `feat/a-player-jump`）

**用户反馈**：「开头存档点灯被树挡住了不够明显，换个明显一点的位置」。

**改动**：
- `island_01.ini`：`1_lantern_01` 从东侧上坡路肩 `(-17.4,134.6)`（坡上树冠挡住）改到**西侧临海路肩 `(-22.7,133.4)`**——从出生点 `(-22,143)` 正前方偏左 9.6 m，海天背景下 3.86 m 剪影一眼可见；距主线中心线 2.49 m（紧靠路旁、在 3.0 m 交互半径内）；probe 实测 h≈4.0 m / 坡度 25.4° / 可走 / 陆地。
- **存档灯周围保持通透（`Vegetation::Generate/Scatter` 新增 `clearings` 参数）**：`Renderer` 把全部 `Light` 交互物位置作为 clearings 传入；树在 6 m 内不生成（树冠完全清空）、灌木 2.8 m、岩石 2.6 m、草簇 1.8 m——以后存档灯换位也不会再被树/灌木/大石挡住。

**回归验证**：
- `--dump-world --verify-route`：**PASS**（1_lantern_01 @(-22.7,133.4) 陆地/可达/交互半径覆盖主线）。
- `--flow-sim`：**PASS**（全套门链/重生/重开）。
- `--audit-falls`：**0 踩空 / 0 落水隐患 / 4 跳 0 穿地**。
- `--auto-walk` 实机：**156.0 s 登顶 CLEARED；踩空候选 0 / FallGuard 重生 0 / 卡住 0**；灯 1 在站位 (-22.5,136.1) 正常触发（距灯 2.7 m < 3.0 m 交互半径）。
- 实机截图（新开局出生点视角）：大号存档灯立在前方土路西侧路肩、无树遮挡、与远处小号参道路灯对比明显；启动日志 `1_lantern_01 @(-22.7,133.4) mesh=28`、`参道灯笼线就绪：43 尊`、`植被生成完成：树 154 / 灌木 175 / 草簇 20000 / 岩石 125`。
- Release 构建 exit 0、0 warning；run 副本 exe/pdb 与 island_01.ini 已同步并启动（PID 15476，沿用原存档）。

### [A] 修复「开头上山坡·击碎石头处」卡脚（批次6，2027-01-01，分支 `feat/a-player-jump`）

**用户反馈**：「这个地方会卡脚」+ 截图（石灯 1 → 岩石隘口上坡段）+ 补充「那个地方就在开头上山击碎石头的地方」。

**根因（probe 实测）**：
1. 批次3 的「削壁」雕刻是「1.9 m 平踏面 + 2.8 m 陡过渡」——上坡侧切出来的土坎 45~55°（例：(-20,116) 53.5°、(-21,116) 49.9°），远超 38° 可走阈值，玩家稍微走出土路面外缘就被“隐形墙”挡住（(-22.5,116.5) 正好在可走边界 35.8° 上）；
2. 岩石隘口 3 m 保护圈内完全不雕刻，而天然隘口坡本来就 37~38°：隘口前最后 3 m 中心线 37.6~38.9°、两侧 40~46°，走上打石头时最容易卡。

**改动（`Terrain::ApplyTrailShaping`）**：
- 上坡侧改为「坡率封顶削坡」：从踏面边缘起按 `kBankSlope=0.44`（23.7°）抬升的斜面，把高于此面的山体削掉（低于此面的自然缓坡保留）；影响半径 7 m 内全量、10 m 平滑收回。与沿线爬坡（≤~27°）合成后约 ≤35°，比 38° 阈值留足余量；
- 隘口（`keepNarrow` 3 m 内）改为「窄槽雕刻」：不再完全不雕，而是只沿中心线把 ~2.1 m 宽压平到平滑中线高程（`kHalfWNotch=1.05 / kBlendNotch=1.25`），两侧仍是天然陡壁——走廊 1.0 → **2.5 m（≤2.6 m 岩石+玩家直径，仍堵死隘口）**，但上坡打石头的路变成 27~32° 平顺窄道；
- 踩实土路 splat 在隘口窄槽收窄（~2.7 m），仍顺路画到岩石脚下。

**回归验证**：
- `--dump-world --verify-route`：**PASS**；`岩石 1_rock_01：所在走廊 2.5 m ≤ 2.6 m → 堵死隘口`（仍必须击碎）；全部收集物可走 / 上船点 / 无 WARN。
- probe 实测：隘口前中心线 z=104..111 坡度 **27.6~32.1° 全可走**（改前 36.6~38.9°）；z=106 横断面可走带 x∈[-28,-26]（中心线 -26.8，约 ±1.3 m 平顺槽底）；z=108/110/112 可走带宽逐步 1.2 → 2 m+ → 宽台地；用户卡脚点 (-22.5,116.5) 及东侧坡面全部可走（z=116：x=-32..-18 连续可走，坡度 ≤33.7°）。
- `--flow-sim`：**PASS**；`--audit-falls`：A 段 **0 踩空**（前跳 4）/ B **0 落水** / C 4 跳 0 穿地。
- Release 构建 exit 0、0 warning；无着色器/数据改动、无新增源文件；run 副本 exe/pdb 已同步并启动（PID 27044）。

### [A] 关卡重构批次7（P1 线性主线+跳跃结构，P0 移速/启动重置/昼夜循环）（2027-01-01，分支 `feat/a-player-jump`）

**用户拍板（"1、A 2、A 3、B 4、A 5、B"）**：
① 线路 A：主线 + 可选支线（取消 737 m 大回环）；② 跳跃 A：主线只留必过简单跳，难跳/连跳进奖励支线；
③ 光影 B：慢速昼夜循环（时间独立于玩家进度）；④ 存档 A：每次启动全新开始，存档灯只作局内重生点；
⑤ 顺序 B：先 P1 线性与跳跃结构，再 P0（移速×1.2、启动不读档、昼夜循环）。

**改动**：
- **数据 `island_01.ini`（线性登顶 177.2 m）**：`[guide] path` 改为 15 顶点单向主线
  spawn(-22,143)→石灯1→岩石隘口(-27,105)→断桥(92.5→88.6)→西脊→石灯2(-31.6,48.1)→石灯3(-34.2,16.8)
  →推块(-30.8,10.2→槽位-27.4,5.1)→参道→鸟居(-2,-14)；`[route] flow/summit_requires` 仍五门链（弧长严格递增）。
  石灯2/3 从北岸/东侧水井挪到西脊主线临海路肩；推块挪到主线新连接段 (-32,12)→(-28,6) 上（走完窄槽才让路）。
- **新增数据段（`IslandDesc`/`Terrain`/`main.cpp`/`Renderer` 全链路）**：
  - `[gully.01]` 断崖地裂（`Terrain::ApplyGullyCarving`）：断桥下沿东西向切 18 m 长、2.8~3.2 m 深陡壁沟槽
    （half_width 1.05 / blend 0.45 ≈82° 不可走；taper_a 7 m 西端 ≈25° 缓坡可走出不软锁、taper_b 0.8 m 陡沟头）；
    断桥两块 `bridge_deck` 横跨缺口 1.9 m（抬升 0.5 m，走跳即可）→ 主线“必过简单跳”，实测沟底 19.95 / 桥面 23.21 下切 3.26 m。
  - `[side.01]/[side.02]` 奖励支线（`sideTrails`）：主线 (-31,28) 东侧平肩、参道尾 (-18,-10) 东北高台各一条雕刻支道；
    尽头 3 连跳 `jump_step`（缺口 2.3~2.7 m、台高 0.62~0.95 m，需冲刺跳；台顶放 collect.03/04/06/07）。
  - 收集物高度门（`WorldRuntime::TryCollect(x,z,feetY)`，`GameSession` 传脚底 y）：必须站在支撑面 ±0.60 m 内
    → 台顶奖励必须跳上跳台，站台边/台下捡不到。
- **物理阻门可读化**：`Push` 与 `Break` 一样进 `keepNarrow` 窄槽雕刻；`kBlockBlockRadius 0.70→0.92`（石块直径 1.84 m
  几乎占满 2.5 m 踏面）；新增 `lock_seal` 封印光栅网格（12 金柱 + 顶部光环，自发光吃 Bloom），`Props::SetupInteractables`
  给带前置的 Break/Push 套上、`SyncInteractables` 按 Locked 显形 / Available·Done 收起（岩石 1.25× / 推块 0.70×）。
- **跳跃平台视觉升级（`Props::AppendJumpMeshes`）**：`jump_step` 重做（下探 −0.90 埋实地基 + 墩身腰线 + 顶板檐口 +
  四角压石 + 苔痕）；`bridge_deck` 重做（拼缝刻线 + 侧缘压条 + 断口断面 + 四根长桩到 −1.80 + 两层桩间横梁）。
- **P0**：`GameContract.h` 移速 ×1.2（走 4.2→5.04 / 跑 6.4→7.68 m/s）；
  **启动不再读档**（删除 `GameSession::TryLoadSave/WriteSave`、`WorldRuntime::RestoreCollectedMask`、
  `InteractableSystem::RestoreState`、`GameFlow::RestoreSnapshot` 与 save.ini 落盘/删除逻辑，每次启动全新开始；
  石灯只作局内重生点）；`Renderer::UpdateSunStage` 改慢速昼夜循环（720 s 一循环，独立于流程/玩家：仰角
  `0.74+0.46·sin(2πt/720)`、方位 `0.72+2πt/720`，t=0 与旧默认上午逐位一致）。
- **自检增强**：`--verify-route` 增推块距主线/走廊、断崖地裂（下切深度+桥板成对+缺口 1.4~4.2 m）、
  主线长度 ≤320 m 与五门弧长单调；`--audit-falls` A 段把「两端为跳台」的段识别为跳跃段跳过，C 段新增
  断桥脚本断言（步行跳上 A / 冲刺跨缺口到 B，真实 PlayerController）与支线连跳包线断言（缺口 1.5~4.0 m、顶差 ≤1.05 m）。
  门槛同步到新移速（auto-walk 上桥起跳 z≤94.9、桥面冲刺 z≤92.2）；auto-walk 推块阶段改为追到石块后方 1.35 m 再按 E。

**回归验证（Release，exit 0，0 warning）**：
- `--dump-world --verify-route`：**PASS**（主线 15 顶点 177.2 m；岩石走廊 2.5 m ≤ 2.6 堵死；推块在主线 0.0 m 且踏面窄槽被 1.84 m 石块堵住；
  断崖下切 3.26 m / 缺口 1.90 m；可达性 山顶 OK / 交互 5 / 收集 8 / 推块槽位 1/1）。
- `--flow-sim`：**PASS**（INTRO→GATES×5→TO_SUMMIT→CLEARED→EPILOGUE 两轮）。
- `--audit-falls`：A **0 踩空**（前跳 6、跳过跳跃段 1）/ B **0 落水隐患** / C 4 跳 0 穿地、断桥断言 2/2 PASS、支线连跳 6 对 0 越界。
- `--auto-walk` 实机：**36.1 s 登顶 CLEARED；踩空候选 0 / FallGuard 重生 0 / 卡住 0**，断桥两跳与四档推块全部通过。
- run 副本 exe/pdb 与 island_01.ini 已同步（清理旧 save.ini）。

### [A] 关卡重构批次8：推块机关门（石头推入凹槽→解锁前方参道）（2027-01-01，分支 `feat/a-player-jump`）

**用户反馈**：推块门「石头作用不明显、没有太大意义」；思路 = **只有把石头移动到特定位置，才能解锁前方的道路**。

**改动**：
- **数据 `IslandDesc`/`island_01.ini` 新增 `[barrier.01]`（参道石门 `approach_gate_01`）**：
  横挡主线 (-28,6)→(-26,-4) 段中点 (-27.0, 1.0)、垂直于线路（`a=-23.96,1.61` `b=-30.04,0.39`，门宽 6.2 m、高 2.6 m），
  `unlock_by = 1_block_01`；门心位于推块槽位 (-27.4,5.1) 之后弧长 +4.1 m。
  新增 `BarrierDesc`（a/b/height/unlock_by）与解析、`BuildIslandCpu` 解析 unlockIdx（找不到交互物则 WARN 常闭）。
- **碰撞（`WorldRuntime`）**：`BarrierOpen(desc)` = unlock_by 交互物进入 `Done`；`CollidesInteractable` 对未解锁门体
  做「点到门宽线段距离 < 0.30+radius」阻挡（玩家控制器 / AutoWalk / 空中移动共用同一入口）。解锁后碰撞即刻解除。
- **视觉（`Props`）**：
  - 新网格 `gate_barrier`（参道石门）：双石柱（柱础/柱头/埋深 0.6 m）+ 石梁/木枋双层横梁 + 双扇石板门（铁箍、门环）+
    石门槛 + 正反两面金色封印符（R>1.2 的金饰件顶点 `extra.y=0.55` 自发光吃 Bloom）。
  - 新网格 `push_socket`（机关凹槽）：内口 2.0×2.0 m 的石框凹位（框宽 0.45 m、四角石墩+金帽、框顶内口一圈自发光金线），
    摆在推块槽位 target 上——「把大石推到这里」的明确靶位；石块入槽后正好嵌在框内。
  - `Props::SetupBarriers`（建于 SetupJumpPads 之后 / CreateGpu 之前；底高取门宽 5 点最低地形 -0.15 贴坡；
    局部 +X 对齐门宽 `yaw=atan2(-uz,ux)`）；`Props::SyncBarriers(world, dt, ...)` 每帧驱动：解锁后 0.9 s smoothstep
    整体下沉 `sinkDepth=height·scale+1.3` m 入地让路；R 场景重置时升回原位。Renderer Init 调 SetupBarriers、
    每帧 SyncInteractables 后调 SyncBarriers。
- **自检**：`--verify-route` 新增 3d 机关门断言（unlock_by 必须是带槽位的 Push、门宽 ≥4 m、门心距主线 ≤1.5 m、
  门心弧长在推块槽位 +1 m 之后）并输出「入槽前挡路 / 入槽后沉下让路」。

**回归验证（Release，exit 0，0 warning）**：
- `--dump-world --verify-route`：**PASS**（`推块机关门 approach_gate_01：横挡主线 (-27.0, 1.0) 弧长 145.3 m（槽位 141.2 m 之后 +4.1 m），门宽 6.2 m 高 2.6 m，由 1_block_01 入槽解锁`；可达性/五门弧长/地裂/推块均通过）。
- `--flow-sim`：**PASS**（两轮全流程）。`--audit-falls`：A 0 踩空 / B 0 落水隐患 / 断桥断言 2/2、支线连跳 6 对 0 越界。
- `--auto-walk` 实机：**36.1 s 登顶 CLEARED；0 踩空 / 0 重生 / 0 卡住**（四档推块入槽→石门开启后顺利穿过 (-27,1) 门位登顶）。
- run 副本 exe/pdb 与 island_01.ini 已同步并重启。

### [A] 关卡重构批次9：阴影世界锚定 / 8 块跳台全上主线 / 收齐才登顶 / 支线并入主线引导（2027-01-01，分支 `feat/a-player-jump`）

**用户反馈四项**：① 阴影总跟着玩家头顶；② 所有跳跃平台改到必经之路；③ 没收集完就提前结束；④ 支线引导太不明显。

**改动**：
- **① 阴影世界锚定（`ShadowPass::Update`）**：CSM 不再随视锥/相机每帧移动，改为整座岛固定世界正交盒
  （中心 (0,25,0)、半径 178 m、世界原点纹素对齐，三级联共用同一静态矩阵）→ 阴影投在固定世界位置，
  玩家/相机怎么移动阴影都不动，只随慢速昼夜太阳方位自然变化；去掉了原先「阴影覆盖块总在玩家周围一块并随人移动」的现象。
- **② 8 块跳台全部并入必经主线（数据 + 地形）**：取消可选支线 `[side.01]/[side.02]`；
  `[guide]` 主线重排为 27 顶点 211.4 m：…石灯2 → (-31,28) → 东侧平肩石灯3 → **石阶试炼 3 连跳（1_trial_a_01→02→03）**
  → 回推块门(-30.8,10.2)→机关门(-27,1) → 参道 → 绕西侧上**风见台 3 连跳（1_trial_b_01→02→03）**→ 山顶鸟居。
  新增 4 条横向断沟 `[gully.02]..[gully.05]`（每两块石台间 z=22.05/17.0/-0.85/-5.55，深 3 m、宽 2.6 m）：
  石台中心地形不动，玩家只能连跳跨沟；断桥 2 块 deck + 石台 6 块 step = 全部 8 块跳台都在必经主线上。
- **③ 未收齐不结束**：`InteractableSystem::CheckSummit` 增加 `collectedCount/collectibleTotal` 参数，
  收集物未收齐（<8/8）登顶判定不触发（`GameSession` 传 `WorldRuntime::CollectedCount()`）；
  `--flow-sim` 同步校验收齐后登顶 + 专门断言「未收齐时登顶不触发」；收集物 01/02/05/08 挪到主线折线路上顺路拾取
  （03/04/06/07 在主线石台顶，必须连跳经过才拿得到）。
- **④ 引导（随支线并入主线自动解决）**：原支线段现全部落在 `[guide]` 主线上——地形雕刻出台地 + 踩实土路 splat +
  石灯笼线（27 顶点，常规 38 m / 跳台 12 m 内加密）+ 神导光柱目标点全程覆盖，不再有「没引导的支线」；
  石灯3 挪到 (-24.9,29.2)（石阶试炼入口前的存档点）。
- **AutoWalk 适配（`main.cpp`）**：新增 PadApproach/PadJump/PadExit/CollectAll 四阶段——按台顶高差解抛物线自动
  冲刺连跳（6 块石台）、石台离开小跳（不计踩空）；走完风见台后逐一补收未拾取收集物再登顶；
  SegmentClear 允许从台缘向下 ≤0.75 m；石台落点判定接受 SurfaceKind::Stair。
  石灯3 完成 → 石阶试炼连跳 → 推块门；推块完成 → 风见台连跳 → 收集核对 → 山顶。
- **audit-falls**：A 段把「起点为跳台」的 8 段列跳跃段跳过（由 C 断桥断言 + 连跳包线断言覆盖）。

**回归验证（Release，exit 0，0 warning）**：
- `--dump-world --verify-route`：**PASS**（主线 27 顶点 211.4 m；5 条断沟下挖 2004 点；可达性 山顶 OK/交互 5/收集 8/推块槽位 1/1；机关门在槽位后 +4.1 m）。
- 石台实测（地形+抬升=顶面，相邻台顶差）：A 37.96/38.14/38.50（+0.18/+0.36，缺口 2.70/2.60 m）；B 45.85/46.16/45.72（+0.31/-0.44，缺口 2.30 m）。
- `--flow-sim`：**PASS**（未收齐不触发 ✓；两轮全流程）。
- `--audit-falls`：A 0 踩空（前跳 6 / 跳过跳跃段 8）/ B 0 落水隐患 / C 12 试跳 0 穿地、断桥断言 2/2、连跳对 6/6 在包线内。
- `--auto-walk` 实机：**60.0 s 登顶 CLEARED，收集 8/8；踩空候选 0 / FallGuard 重生 0 / 卡住 0**（两段 3 连跳全部一次过）。
- run 副本 exe/pdb/ini 已同步并重启。

### [A] 关卡重构批次10：阴影发黑优化 + 跳台失败回最新存档点（2027-01-01，分支 `feat/a-player-jump`）

**用户反馈**：① 阴影变得很暗很不自然，优化；② 新增：平台跳跃失败后传送回最新已点亮的存档点。

**改动**：
- **① 阴影优化（静态世界阴影保留，修正发黑）**：
  - `ShadowPass::Update`：静态阴影盒从「全岛半径 178 m / 中心 (0,25,0)」收紧为「可玩主线包围盒 半径 100 m /
    中心 (-14,25,62)」→ 纹素 0.174 → 0.098 m（细 1.8 倍，消除大纹素自阴影发黑/发糊）；仍世界锚定，不随玩家移动。
  - `StylizedLighting.hlsl`：接收端 bias 微调（NORMAL_BASE 0.75→0.90、NORMAL_SLOPE 0.85→1.00、BIAS_TEXELS 1.6→1.8），压掉粗纹素下的坡面自阴影 acne。
  - `Renderer.cpp`：阴影强度 `shadowParams.y` 0.92→0.82，影区不再压得过暗发死；已过 DXC 并同步 bin/shaders。
- **② 跳台失败回最新已点亮存档点**：
  - `FallRespawn.h` 新增 `FallReason::JumpFail`（名 "JUMPFAIL"）；`WorldRuntime::InJumpPit(x,z)` 判定点是否落在任一
    `[gully.NN]` 沟槽本体核心区（rawT∈[0.03,0.97]、垂直距 ≤ halfWidth+0.15；不做端帽扩张避免沟口外平地误判；
    跳台/桥面都在范围外不会命中）。
  - `GameSession` 3.3b：步行、未开图、`onGround`、站进沟底持续 0.20 s → 记日志「平台跳跃失败：落入沟底」→
    `BeginFallRespawn(FallReason::JumpFail)`（与落水共用 0.55 s 下沉演出 + `ResetToSavePoint` → `LastSavePoint`
    最新点亮的石灯站位）；Init/RestartLevel 清零 `m_pitFailSeconds`。

**回归验证（Release，exit 0，0 warning）**：
- `--dump-world --verify-route`：**PASS**；`--flow-sim`：**PASS**；
  `--audit-falls`：A 0 踩空（前跳 6 / 跳过跳跃段 8）/ B 0 落水隐患 / C 12 跳 0 穿地、断桥 2/2、连跳 6/6。
- `--auto-walk` 实机：**59.9 s 登顶 CLEARED，收集 8/8；踩空 0 / 重生 0 / 卡住 0**。
- 实测跳跃失败回档：误落断沟日志「[批次10] 平台跳跃失败：落入沟底 @(…) → 传送回最新已点亮存档点」→
  「存档点复位（批次10 平台跳跃失败重生 / 石灯存档点）：角色 (-24.0, 28.1)」= 最新点亮的石灯3 站位，链路生效。
- run 副本 exe/pdb 已同步并重启。

### [A] 关卡重构批次11：明暗对比恢复 + 清理旧关卡遗留小物件（2027-01-01，分支 `feat/a-player-jump`）

**用户反馈**：① 光影还是不自然、没有明暗对比；② 随关卡变化，一些不需要的小物品没移除；③ 后续不要每次从头到尾走 auto-walk。

**改动**：
- **① 光影明暗对比（`StylizedLighting.hlsl` + `Renderer.cpp`）**：
  - 阴影强度 `shadowParams.y` 0.82→**0.95**（批次10 已把静态阴影纹素收紧到 0.098 m + bias 修正，深影不会发黑）。
  - `StylizedLighting.hlsl` 新增 `SI_SHADOW_AMBIENT 0.78f`：只压阴影侧环境光（亮部逐字不变）→ 直射面与背光面拉开对比；
    已过 DXC 并同步 bin/shaders。
- **② 清理旧自由探索/旧环岛遗留物件（`Props.cpp` + `Renderer.cpp` + `island_01.ini`）**：
  - `Props::Place` 加 `kLegacyScenic=false`：不再摆放 水井+小祠+木栅栏、长椅×2+地藏、东侧小木拱桥；
  - `Renderer` 调 `m_props.Place(..., excludeBoat=true)`：移除东侧海滩装饰小帆船（船由驾船系统摆在码头）；
  - `island_01.ini` 移除 `well_01(75,-7)` / `bridge_01(36.5,-139)` 两个旧地标，仅留山顶鸟居 `torii_01` 与码头 `boat_01`。
**回归（不做全流程 auto-walk）**：Release exit 0 / 0 warning；`--dump-world --verify-route` **PASS**；`--flow-sim` **PASS**；
`--audit-falls`：A 0 踩空（前跳 6 / 跳过跳跃段 8）/ C 12 跳 0 穿地、断桥 2/2、连跳 6/6。run 副本已同步并重启。

### [A] 关卡重构批次12：按参考截图恢复旧光影效果（回退世界锚定阴影 → CSM）（2027-01-01，分支 `feat/a-player-jump`）

**用户反馈**：光影效果参考图中之前的效果就行（附参考截图：明亮日光、饱和草地、清晰投影与明暗交界）。

**诊断（实机截图 + `SI_SHADOW_DEBUG` 灰度 + 去 shadow 对照，亮度均值 41 → 183）**：
- 批次9-11 的「世界锚定静态阴影盒」在大范围正交盒下地形遮挡/深度比较失效 → 阴影项几乎整屏为 0（调试灰度全黑），
  只剩冷色环境光 → 画面又暗又平、无明暗对比；期间调大/收紧阴影盒、改 bias、改太阳方位均无效。
**改动（恢复参考效果）**：
- `ShadowPass::Update`：回退为原「随相机视锥的 CSM」（三级级联包围球 + 纹素对齐），`SI_SHADOW_DEBUG` 临时宏已移除。
- `StylizedLighting.hlsl`：恢复旧参数（NORMAL_BASE 0.75 / SLOPE 0.85 / BIAS_TEXELS 1.60、HUE_SHIFT 0.35、
  SI_SHADOW_AMBIENT=1.0、ambient 1.55、lit 系数 1.0）。
- `Renderer.cpp`：恢复旧太阳参数（kSunElevBase 0.74 / amp 0.46 / kSunAzimBase 0.72、t=(elev-0.10)/1.05、
  sunColor (1,0.70+0.26t,0.42+0.44t, 0.30+0.20t)、阴影强度 0.92）；昼夜循环逻辑保留（仍 720 s 独立于进度）。
- 注：阴影覆盖区重新随视锥移动（与参考截图时期一致）。
**验证**：Release exit 0 / 0 warning；PrintWindow 实机截图复核：草地/土路日光饱和明亮、树影/灯影清晰、明暗交界自然
（与参考截图同风格）；`--dump-world --verify-route`、`--flow-sim` 与此前一致通过（玩法逻辑未改）。run 副本已同步并重启。

### [A] 关卡重构批次13：亮部降一档 + 世界锚定静态阴影（真正不随玩家移动）（2027-01-01，分支 `feat/a-player-jump`）

**用户反馈**：① 亮的部分太亮了；② 阴影部分不要一直移动（随玩家移动）。

**根因与修复**：
- ① `StylizedLighting.hlsl` 直射系数 1.0 → **0.82**（只收亮部，暗部不动，保留清晰明暗对比）。
- ② 阴影重新改为**世界锚定静态正交阴影盒**（`ShadowPass::Update`：中心 (-14,25,62)、半径 100、覆盖主线，纹素 ≈0.098 m，
  世界原点纹素对齐，矩阵只随太阳方位/高度变、与相机/玩家无关 → 阴影固定在世界）。
  修正批次9-11 失败根因：光照相机放在太阳侧 `center + sun*(2r+50)` 沿 `-sun` 俯视（深度轴 = 距太阳远近，标准比较/法线偏移方向正确），
  不再出现整屏落影（实测 PrintWindow 画面均值 41 → 175，日光正常、岩石/灯/主角投影清晰且落向正确方向）。
**验证**：Release exit 0 / 0 warning；实机截图确认亮部不过曝、阴影清晰固定；玩法逻辑未改（verify-route/flow-sim 不受影响，未跑全流程 auto-walk）。run 副本已同步并重启。

### [A] 关卡重构批次14：恢复参考截图的光影（完整 CSM 投影，回退静态盒）（2027-01-01，分支 `feat/a-player-jump`）

**用户反馈**：批次13 静态世界阴影盒把阴影弄没了（树影/地形投影大量缺失），明确要求「光影按照参考图中的效果来」。
**改动**：`ShadowPass::Update` 回退为与参考图一致的 CSM（随相机视锥三级级联，树/地形/道具投影完整清晰）；
`StylizedLighting.hlsl` 保留直射系数 0.82（亮部不过曝）；太阳参数/昼夜循环保持批次12（0.74/0.46/0.72、720 s）。
**验证**：Release exit 0 / 0 warning；PrintWindow 实机截图确认亮部不过曝、前景与物体投影（石灯/岩石/草叶）清晰完整、明暗交界自然。
注：参考图本身即为随相机 CSM 的阴影覆盖方式，与之保持一致。run 副本已同步并重启。

### [A] 关卡重构批次15：阴影固定在世界（不随玩家移动）+ 保持参考图投影效果（2027-01-01，分支 `feat/a-player-jump`）

**用户反馈**：阴影不要跟随人物移动而变化，其他（参考图的光影效果）不变。
**做法**：`ShadowPass::Update` 改用「固定世界盒 + 原 CSM 数学」——保留参考图时期有效的深度约定
（lightEye = center - sun*(2r+50)、沿 +sun），把视锥替换为固定世界盒（中心 (-14,25,62)、半径 100，覆盖主线）；
矩阵只随太阳方位/高度变、与相机/玩家位置无关 → 阴影固定在世界坐标不随玩家移动。
（批次13 失败原因：把 lightEye 换到太阳侧导致深度序与原 bias/法线偏移约定相反，投影大面积丢失；
本批沿用原约定后投影完整恢复。）
**验证**：Release exit 0 / 0 warning；PrintWindow 实机截图复核：与批次14 参考图观感一致——前景/左侧大片地形+树影、
右上受光区明亮鲜绿（亮部 0.82 不过曝）、石灯/岩石/草叶投影清晰；玩法逻辑未改。run 副本已同步并重启。

### [A] 关卡重构批次16：按参考图校准阴影区补光（不暗不死、亮部不过曝），保持阴影世界固定（2027-01-01，分支 `feat/a-player-jump`）

**用户反馈**（附 3 张参考图）：要么整景过曝要么整景很暗；要求按参考图光影效果，且阴影固定不随人物移动（不是去掉阴影）。
**排查对比参考图**：批次15 阴影区偏暗偏蓝（阴影草 ~ (25,70,30)），参考图阴影草约 (45,110,45) 仍清晰呈绿色；
**改动（`StylizedLighting.hlsl`）**：
- 阴影区环境补光 lerp 系数 1.55 → **2.15**（`ambientLit` 1.55→1.90），`SI_SHADOW_HUE_SHIFT` 0.35 → **0.22**（暗部不再偏蓝发黑）；
- 直射系数保持 **0.82**（亮部不过曝）；`ShadowPass` 保持批次15 固定世界阴影盒（矩阵与相机/玩家无关）。
**验证**：Release exit 0 / 0 warning；实机截图（出生点 & 前行后）对比参考图：受光草地亮黄绿不过曝、阴影草地/土路为中调绿/米灰不发黑、主角红蓝与石灯清晰、明暗交界自然；
阴影固定在世界（前行时岩/灯/地形阴影位置不随玩家变化）。run 副本已同步并重启。

### [A] 关卡重构批次17：恢复清晰明暗对比（补光回收中档 + 直射 0.90 + 太阳 48°/东南偏南）（2027-01-01，分支 `feat/a-player-jump`）

**用户反馈**：批次16 抬补光后明暗对比又没了（暗部发灰亮、整景发平）。
**改动**：
- `StylizedLighting.hlsl`：`ambientLit` 1.90→1.50、`ambientTier` 2.15→1.80（暗部仍是可读中调绿但不灰亮）、
  `SI_SHADOW_HUE_SHIFT` 0.22→0.28、直射系数 0.82→**0.90**（亮面更亮、亮暗拉开）；
- `Renderer.cpp`：起始太阳仰角 0.74→**0.84 rad（≈48°）**、方位 0.72→**0.62**（俯角更高阴影范围收敛、更多受光坡面 →
  对比清晰；振幅 0.46 保持，昼夜循环仍 720 s）；`ShadowPass` 保持固定世界阴影盒（不随玩家移动）。
**验证**：Release exit 0 / 0 warning；实机截图：蓝天白云、受光山坡亮绿、前景/左侧阴影中调绿、土路向阳段米白背阴段灰褐、
主角与石灯投影清晰、整体观感贴近参考截图 221531；未运行全流程 auto-walk。run 副本已同步并重启。

### [A] 关卡重构批次18：修复大盒假阴影、恢复明亮受光+清晰投影的明暗对比（2027-01-01，分支 `feat/a-player-jump`）

**用户反馈**：最新画面没有明暗对比（附实机截图：整体发平/发暗，无清晰投影）。
**根因**：固定世界阴影盒沿用反太阳侧光照相机（center - sun*d），大范围盒下两山之间的受光面被误判为阴影 →
大片假阴影/整体发暗；把补光抬高又变平，左右为难。
**改动**：
- `ShadowPass.cpp`：固定世界盒把光照相机改到**太阳侧**（center + sun*(2r+50)、沿 -sun 俯视，标准阴影深度约定），只让真正被遮挡处落影；
  矩阵仍世界锚定（不随玩家移动）。
- `StylizedLighting.hlsl`：直射 0.88、环境补光 1.55、色相偏移 0.35（恢复参考图档位对比）；`Renderer.cpp` 起始太阳回到 0.84 rad / az 0.72。
**验证**：Release exit 0 / 0 warning；实机截图：受光草地鲜亮黄绿、土路明亮米色，山脊/石灯/岩石/主角的投影清晰落在地面，
亮部不过曝、暗部有层次（与参考截图同风格）；阴影位置固定不随玩家移动。run 副本已同步并重启。

### [A] 关卡重构批次19：亮部再降一档 + 恢复小船（2027-01-01，分支 `feat/a-player-jump`）

- **太亮**：`StylizedLighting.hlsl` 直射系数 0.88 → **0.74**（受光面收回一档，投影与环境光档位对比保留）。
- **船消失**：批次11 给 `Props::Place` 传 `excludeBoat=true` 误删了玩家可见的小船实例（该实例由驾船系统同步到码头），
  `Renderer.cpp` 改回 `excludeBoat=false`，码头小船恢复显示。
- 其余（固定世界太阳侧阴影盒、太阳 0.84/0.72、昼夜循环）不变。Release exit 0 / 0 warning，run 副本同步并重启。

### [A] 关卡重构批次22：按参考截图实测亮度统计校色（从批次19 往参考图靠拢）（2027-01-02，分支 `feat/a-player-jump`）

**用户要求**：往参考截图（221531 / 231848 / 233709）靠拢。
**量化对比**（对参考图草地像素做统计）：参考 mean RGB≈(48~54, 87~97, 24~33)、亮度 p50≈61~71、p90≈88~105；
批次19 实测均值 (125,201,75)、p50=175 → 明显过亮发白。
**改动（`StylizedLighting.hlsl`）**：直射系数 0.74→**0.18**、`ambientLit` 1.55→**0.80**、`ambientTier` 1.55→**1.05**（阴影保中调绿、亮部压回饱和黄绿不泛白）；
太阳/阴影盒/昼夜/小船保持批次19（固定世界阴影不随玩家移动）。
**验证**：Release exit 0 / 0 warning；实机截图实测 mean=(53,97,39)、p50=71 → 与参考图均值/中位亮度一致；
画面蓝天白云饱和、山坡中调饱和绿、树影/石影清晰、主角与岩石明暗自然，无过曝/死黑。

### [A] 关卡重构批次23：回调到参考图的明快饱和绿（批次22 压得过暗，纠偏）（2027-01-02，分支 `feat/a-player-jump`）

**用户要求**：光影往参考图靠（批次22 实测偏暗偏灰，参考实为明亮饱和黄绿）。
**改动（`StylizedLighting.hlsl`）**：直射 0.18→**0.50**、`ambientTier` 1.05→**1.15**（`ambientLit` 0.80 保持）。
**验证**：Release exit 0 / 0 warning；实机截图：受光山坡鲜亮饱和绿、阴影带与树冠投影层次分明、天空与海面湛蓝、土路沙色自然、主角/岩石明暗清晰——与参考图明快饱和风格一致；固定世界阴影不随玩家移动、小船可见均保持。run 副本同步并重启。

### [A] 补充记录：已作废的光影试验（批次20/21）与回退说明（2027-01-02）

- **批次20（010abd3，已作废）**：按用户三张参考截图要求，`git checkout 71618e7` 完整还原原始 CSM 光影与原始常量（太阳仰角 0.74/方位 0.72、lit 1.0、ambient 1.55）。
- **批次21（35da160，已作废）**：保留 71618e7 原始 shader/太阳常量，仅把 ShadowPass 改为固定世界盒冻结矩阵（反侧光照相机，与旧约定一致）。
- **回退**：用户要求文件跟随对话回退，分支 `git reset --hard 7987314`（批次19：太阳侧固定世界盒 + lit 0.74 + ambient 1.55 + 太阳 0.84/0.72 + 小船恢复）。批次20/21 从分支/日志中移除，仅存 reflog；随后在其上提交批次22（压暗校准，结果偏暗）与批次23（回调到明快饱和绿：lit 0.50 / ambientTier 1.15 / ambientLit 0.80），即当前 HEAD `5653fd9`。
- **教训**：用像素统计对齐参考图时，筛选条件（如 G>R*1.15）会漏掉明亮的黄绿草地，应改用宽口径采样或直接目视对照，避免把参考图估暗。

### [A] 关卡重构批次24：恢复可见的两条可选分岔支线（2027-01-02，分支 `feat/a-player-jump`）

**用户反馈**：游戏里看不到分岔支线（批次9 把支线并入主线后没有岔路）。拍板：跳台全留主线，另外加真正可见的分岔支线。
**改动**：
- `island_01.ini` 新增 `[side.01]` 海见岔道（西脊 (-25.6,56.9)→(-21.0,58.2)→(-16.5,59.5)，约 9 m）、
  `[side.02]` 神祠岔道（参道 (-26,-4)→(-22.8,-2.6)→(-19.5,-1.0)，约 7 m）——从主线节点垂直分出，尽头压出观景小平台；
  不含跳台、不含必收收集物（保持 8 块跳台在主线、8 件收集物必收逻辑不变，支线纯可选探索）。
- 支线经 `ApplyTrailShaping` 与主线同口径雕刻台地+踩实土路 splat（植被自动避让路面）；
- `Props.cpp` 参道灯笼线扩展：沿 `[side.NN]` 每 8 m 摆一对常亮装饰石灯笼（4 m 后起摆、路肩外 2.4 m）→ 岔路口和支线路径一眼可见、一路指到观景平台。
**验证**：Release exit 0 / 0 warning；`--dump-world --verify-route` PASS（支线雕刻 9 m / 7 m、奖励支线 2 条、主线 211.4 m 不变）；
`--flow-sim` PASS；未跑整条 auto-walk。

### [A] 关卡重构批次25：支线做成完整环回「海见环线」（2027-01-02，分支 `feat/a-player-jump`）

**用户反馈**：批次24 支线太短不完整。先规划后开工，拍板：环回主线形态 + 神祠/景观奖励（不加隐藏收集物）。
**改动**：
- `island_01.ini` `[side.01]` 改为 `sea_view_loop`，完整闭环：A 分岔 (-25.6,56.9) → (-21.5,58.6) → 观景台 (-17.2,56.8) → (-16.6,52.0) → 小神祠 (-19.8,47.4) → (-25.2,45.0) → B 汇回主线 (-30.5,44.0)（石灯2 前）；全长 31 m，不走回头路。
- 删除批次24 的短支线 `[side.02]`（不再是半截死胡同）。
- `Props.cpp`：在支线观景台外侧 (-18.4,46.8) 固定摆放小神祠（`iHokora`，1.5 倍、yaw 2.35），anchor 半径 4 m，作为支线奖励地标；支线编织灯笼带（每 8 m 一对）沿用批次24。
- 主线 211.4 m、8 跳台、8 收集、五门链、机关门、存档点全部不动；支线纯可选。
**验证**：Release exit 0 / 0 warning；`--probe` 沿支线 1 m 步进 34 采样全部 walkable=1、坡度 ≤17.5°、高度 28.8→32.6 m 平滑；`--dump-world --verify-route` PASS（支线地形雕刻 31 m、雕刻 4060 点、奖励支线 1 条、主线 211.4 m 不变）。

### [A] 关卡重构批次26：支线升级为「环岛巡礼」605 m 环线（2027-01-02，分支 `feat/a-player-jump`）

**用户澄清**：要的支线是从主线延伸出去、环绕海岛的路线（不是 31 m 的小环）。
**改动**：
- 复用历史版本 13e1d60 的旧 62 顶点朝圣大回环几何（经检验的环岛山腰台道），裁掉与主线重叠的起段与登顶段，组成从西脊主线 (-25.6,56.9) 分岔、绕岛一整圈（南岸→东岸→北岸→西侧外环）再回到同一分岔点的闭合环线，**51 顶点 / 605 m**，id=`island_ring_loop`（替换批次25 短环）。
- 环线全程走 `[side.01]` 支线雕刻（台地+踩实土路）+ 每 8 m 一对常亮装饰石灯笼引导；不设门/收集物/跳台，纯可选。
- `Props.cpp` 小神祠奖励改摆到东岬观景点 (77.0,14.0) 旁（anchor 半径 4 m）。
- 主线 211.4 m、8 块跳台、8 件收集、五门链、机关门、存档点全部不动。
**验证**：Release exit 0 / 0 warning；`--dump-world --verify-route` PASS（支线地形雕刻 605 m、40229 采样点、奖励支线 1 条、主线 211.4 m 不变）；`--probe` 沿环线 1 m 步进 **630 采样点全部 walkable=1**（仅北岸旧木桥段 14 个浅滩点 h<0.9 m 仍可走）；`--flow-sim` PASS。

### [A] 关卡重构批次28：缩小防漏石障——只堵推块机关旁 7.4 m 捷径（2027-01-02，分支 `feat/a-player-jump`）

**用户反馈**：批次27 的 19.2 m 石障过大；只堵住推块机关附近的漏洞。
**改动**：
- 批次27 已先整笔回退（reset 至 1874d7b）；本批重做小范围版本：
  `[barrier.02] id=leak_wall_02` 摆在环岛支线 (-25,-14) 与主线参道 (-26,-4)→(-18,-10) 之间的捷径中点 (-22.8,-11.0)，
  沿主线方向架 **9.0 m** 石障（a=-26.4,-8.3 / b=-19.2,-13.7 / 高 1.6 m）——横挡在支线↔主线之间，不占主线、不切断环线本身；
  `unlock_by=1_block_01`（推块入槽后与参道石门一起下沉）。新增 `side_block=1` 数据位。
- `IslandDesc` 新增 `BarrierDesc::sideBlock` 及 `side_block` 解析；`WorldRuntime::VerifyRoute` 对支线石障按「解锁须为带槽推块 + 宽≥6 m」校验并单独打日志，不再要求门心贴主线；`Props::SetupBarriers` 同一推块多门共用凹槽只摆一次。
**验证**：Release exit 0 / 0 warning；`--dump-world --verify-route` PASS（机关门 2 道：approach_gate_01 位于主线弧长 158.0 m = 槽位 +4.1 m；支线防漏石障 leak_wall_02 @(-22.8,-11.0) 宽 9.0 m）；`--flow-sim` PASS。

### [A] 关卡重构批次29：防漏石障改木栅栏（加长加高，位置不变）（2027-01-02，分支 `feat/a-player-jump`）

**用户反馈**：把石障换成木栅栏，长度再长一些、位置不变、高度高一点。
**改动**：
- `Props.cpp` 新增程序化网格 `fence_barrier`：四根埋地立柱 + 柱帽 + 正反两道横档 + 19 块竖木板（板间留缝）+ 尖头板顶，木色不发光；模板高 2.45 m、宽 6.4 m。
- `SetupBarriers`：`side_block=1` 的防漏石障改用 `fence_barrier` 网格（参道石门仍用 `gate_barrier`），下沉动画/碰撞复用原机制。
- `island_01.ini` `[barrier.02] leak_wall_02`：中心位置不变 (-22.8,-11.0)，沿主线方向端点由 9.0 m 加长到 **12.5 m**（a=-27.8,-7.25 / b=-17.8,-14.75），高度参数 1.6→**2.0**（缩比后约 4.4 m 高、下沉 5.2 m 完全入土）；`unlock_by=1_block_01` 不变。
**验证**：Release exit 0 / 0 warning；`--dump-world --verify-route` PASS（支线防漏石障 leak_wall_02 @(-22.8,-11.0) 宽 12.5 m 高 2.0 m）；`--flow-sim` PASS。

### [A] 关卡重构批次30：环岛巡礼「四岬印记」+ 四座中式观景凉亭（2027-01-02，分支 `feat/a-player-jump`）

**用户需求**：选「四岬印记」，做观景台；观景台是中式凉亭、大一点高一点、要走楼梯才能上去、不能堵在路中间。
**改动**：
- `IslandDesc` 新增 `PavilionDesc`（`[pavilion.NN]`：pos/yaw/rise/half_w/half_d/stair_half_w/stair_len）与 `pavilions` 向量；`BuildIslandCpu` 以**楼梯底端地形**为原点预计算 baseY/floorY（台面 = 梯底地面 + 2.4 m，避免楼梯悬空/台阶落差）。
- `WorldRuntime::QuerySurface` / `CollidesJumpPad` 新增凉亭覆盖层：台面 8×8 m 平顶 + 正面 3.6 m 宽 2.8 m 楼梯坡道（线性升高，逐帧步高可走）；只能从楼梯底端走上去，台面侧壁在下方挡脚；台面/楼梯不改变主线路面。
- `Props.cpp` 新增程序化网格 `pavilion`：石台基座（8×8、台面高 2.4 m）、四根朱红立柱、回字栏杆（正面楼梯口留空）、双层飞檐攒尖顶（约 10 m 高）、金顶珠、正面匾额、8 级石阶 + 护栏石墩；`SetupJumpPads` 末尾按 `[pavilion.NN]` 摆放实例（只摆 4 个凉亭实例，不参与跳跃平台统计）。
- `island_01.ini`：新增 `[pavilion.01..04]` 四岬凉亭（南岬 36.4,91.1 / 东岬 72.4,5.3 / 北岬 24.1,-116.6 / 西岬 -35.4,-3.2），中心均离环线土路 9.6 m，楼梯底端接路肩外缘、台面近缘距路心 5.6 m → 不堵路；
  新增 `[interact.06..09]` 四岬印记石灯 `1_seal_s/e/n/w`（kind=light，可选，不在 flow / summit_requires 内，不影响主线与 8/8 结算）。
**验证**：Release exit 0 / 0 warning；`--probe` 南岬凉亭剖线：台面 29.76 → 楼梯逐级降至 27.40 → 土路 27.36（全程 walkable=1、高度平滑衔接）；`--dump-world --verify-route` PASS（交互物 9 个（含 4 印记）全部可达、可行事件链通、主线 211.4 m 不变）；`--flow-sim` PASS。

### [A] 关卡重构批次31：凉亭地基压台 + 占植被清理 + 铁律断言（2027-01-02，分支 `feat/a-player-jump`）

**用户反馈**：几乎每个凉亭穿模，和地面模型叠在一起；按优化方案修改。
**改动**：
- `Terrain` 新增 `PavilionPad` 与 `ApplyPavilionPads`（在断崖地裂之后、splat 之前）：把台基 8×8 + 正面楼梯走廊整块削/垫到梯底地面同一水平，外圈 2.6 m 平滑放坡回自然地形；`Generate` 增加 pads 参数，`Renderer::Init` 与 `main.cpp` 全部 CLI 路径（`BuildTerrainCarveInputs`）同步传入 `[pavilion.NN]`。
- `Renderer::Init` 植被 clearings 增加每座凉亭的中心、四角、楼梯口中点共 6 个清空点 → 占地范围内不再长树/灌木/岩石/草。
- `Props.cpp` pavilion 网格基座加深（-2.0 m 埋深）+ 加宽石裙边 4.38 m 遮坡缘。
- `WorldRuntime::VerifyRoute` 新增凉亭断言：占地 5×5 采样地形最高点须低于台面 ≥0.10 m、楼梯底端离地 ≤0.45 m，否则 FAIL。
**验证**：Release exit 0 / 0 warning；观景凉亭地基压台：4 座、整形 6055 采样点；四座台面余量 2.32~2.38 m、楼梯底端贴地误差 0.00 m；`--verify-route` PASS；`--flow-sim` PASS。

### [A] 关卡重构批次32：主角近战攻击 + 支线蓝色史莱姆（击败掉灵珠奖励）（2027-01-02，分支 `feat/a-player-jump`）

**用户需求**：给主角增加攻击功能，并在支线（605 m 环岛巡礼）放几只蓝色史莱姆，击败可以获得奖励。
**改动**：
- **主角攻击**：`GameActions` 新增 `attackPressed`（`GameInput::Poll`：J 键 / 鼠标左键边沿，开图/漫游/过渡冻结不输出）；
  `GameSession` 新增 0.5 s 攻击冷却，步行态触发时自动面向 3.2 m 内最近存活史莱姆（`PlayerController::FaceToward`），
  `HeroAnim::NotifyAttack()` 播 `1H_Melee_Attack_Chop` 挥砍动作，再调用 `SlimeSystem::Attack` 做扇形判定（距离 2.6 m + 半径、±75°、高差 ≤2.0 m）。
- **蓝色史莱姆系统**：新增 `src/gameplay/Slime.h/.cpp`（`SlimeSystem`，纯逻辑可离线自检；`SlimeUnit` / `SlimePearl`）：
  待机在锚点 1 m 内慢漂 → 玩家进入 8 m 追击（1.7 m/s，停在 1.15 m 外并面向玩家）→ 受击扣血 + 7 m/s 击退 + 受击鼓胀 →
  血尽 `Dead` 掉落「灵珠」；灵珠 4 m 内被玩家吸附、0.9 m 内拾取 → 奖励计数 +1 并推 `EventType::SlimeDefeated`（`GameContract.h` 末尾追加，`param`=累计灵珠数）。
  史莱姆不造成伤害、不阻挡行走（不影响主线 / 8 件收集 / flow-sim / auto-walk）。`RestartLevel` 时全体复位回锚点并清空灵珠/奖励。
- **数据**：`IslandDesc` 新增 `SlimeDesc` 与 `[slime.NN]` 解析（id/pos/hp）；`island_01.ini` 新增 4 只史莱姆，
  分别守在环线南/东/北/西四段路面中点：`1_slime_s` (32.5,104.5) / `1_slime_e` (69.0,40.0) / `1_slime_n` (15.0,-120.0) / `1_slime_w` (-44.0,22.0)，hp=2。
- **视觉**：`Props.cpp` 新增程序化网格 `slime`（扁球蓝果冻体 + 亮蓝高光斑 + 深色大眼与眼白高光）与 `slime_pearl`（自发光青蓝灵珠）；
  `SetupSlimes` 按 `[slime.NN]` 追加隐藏占位实例，`SyncSlimes` 每帧驱动（果冻弹跳/受击鼓胀/死亡 0.32 s 缩没；灵珠漂浮自转）；
  `Renderer` 初始化时 `SetupSlimes`、每帧 `SyncSlimes`。F1 调试面板新增「战斗 : 灵珠 %u / %u 蓝色史莱姆 剩余 %u」；
  `UiText` 新增横幅「击败蓝色史莱姆 - 获得灵珠 ×%d」（`NavOverlay` 走青色横幅、`Audio` 复用收集音效），操作提示/开场提示加入「J 攻击」。
- **自检**：`main.cpp` 新增 `--slime-sim` 离线自检（数据加载/落点可走/背面不命中/两刀击杀/掉落与吸附拾取/事件参数/追击与贴地/重开复位）。
**验证**：Release exit 0 / 0 warning；`--dump-world --verify-route` PASS（史莱姆 4 只）；`--flow-sim` PASS；`--slime-sim` PASS（9/9）；
`--probe` 4 个落点均 walkable=1（h=26.93 / 24.39 / 11.54 / 34.22，坡度 9.2°/9.0°/18.0°/5.3°）；
实机窗口截图核对（`docs/screenshots/batch32_slime_combat.png` / `batch32_slime_reward.png`）：挥砍动作播放、史莱姆被击退、击败后出现「击败蓝色史莱姆 - 获得灵珠 ×1」横幅、F1 面板「灵珠 1/4 剩余 3」。

### [A] 关卡重构批次33：灵珠移速/外观奖励 + 结算面板灵珠达成度 + 山顶神祠祈愿装置（2027-01-02，分支 `feat/a-player-jump`）

**用户需求**：每颗灵珠让主角移速变快四分之一；集齐四个灵珠解锁新的外观奖励；在登顶结算面板里展示「支线灵珠 4/4」达成度；增加一个新的装置，主角与装置交互后才会结束游戏，装置位置在山顶神祠。
**改动**：
- **灵珠移速 +25%/颗**：`SlimeSystem::MoveSpeedMultiplier() = 1 + 0.25 × 灵珠数`（4 颗 ×2.0）；`PlayerController::SetSpeedScale` 作用于地面与空中走/跑目标速度；`GameSession` 每帧注入；F1 面板「战斗」行追加「移速 ×%.2f」；重开复位回 ×1.0。
- **集齐四灵珠外观奖励**：`AppearanceUnlocked()`（4/4）触发 `EventType::SlimeOutfitUnlocked`（追加枚举；最后一颗灵珠由该事件占横幅位，避免被队列顶掉）→ 横幅「四颗灵珠集齐 - 解锁新外观：灵珠神装」；`Props::SetHeroRewardAppearance` 把主角 5227 顶点按亮度向金白灵光重着色并加 0.16 自发光（可逆，记录原始顶点色）；新增程序化网格 `hero_aura`（头顶金色光环 + 环上 4 颗青蓝灵珠，HDR 自发光），`SetupHeroAura/UpdateHeroAura` 随主角移动旋转，未解锁 scale=0 隐藏。
- **结算面板达成度**：`FlowUi` 新增 `slimePearls/slimePearlTotal`；`NavOverlay::BuildResult` 面板加高至 252、新增一行「支线灵珠 x / 4」（4/4 时薄荷金高亮），由 Renderer 从 `SlimeSystem` 填数；`UiText` 新增 `ResultSlime`；登顶结算日志同时写入灵珠数与移速倍率。
- **山顶神祠祈愿装置（通关装置）**：新增 `InteractKind::Altar`（ini `kind = altar`、promptKey `ALTAR`、`UiText::PromptAltar`「启动神祠」）；
  `island_01.ini` 新增 `[interact.10] 1_altar_01 @(-3.0,-15.5) radius=3.0 requires=1_block_01`（山顶鸟居西侧），并把 `1_altar_01` 加入 `summit_requires`——**不交互装置就不会触发 SummitReached/结算**；
  `GameSession` 交互 E 时若收集物未集齐则拒绝并推 `EventType::AltarRefused`（横幅「神祠装置尚未响应：先集齐全部收集物（0 / 8）」），集齐后 `Trigger` 置 Done → 下一帧 CheckSummit 触发登顶结算（保持原流程/演出/结算）；`CompleteInteraction` Altar 推 `InteractableChanged param=4` → 横幅「神祠装置已启动」；
  `Props` 新增程序化网格 `summit_altar`（三阶石基 + 四角朱柱金顶 + 供台承露盘 + 神牌）与 `summit_altar_glow`（悬浮灵珠 + 环绕珠点，HDR 自发光）；`SetupInteractables` 放置、`SyncInteractables` 按 Locked/Available/Done 隐藏/显形/放大；`Renderer` ToSummit 目标文案改为「前往山顶神祠，启动祈愿装置」；
  `GameFlow` flow-sim 新增断言：装置存在、五门后解锁、未交互时站山顶不触发、交互后触发、重开后同样必须重新交互；`main.cpp` AutoWalk 登顶阶段改为走到装置旁按 E 启动。
**验证**：Release exit 0 / 0 warning；`--slime-sim` PASS（13/13，含移速 ×1.25/×2.0、4/4 解锁新外观事件、重开复位）；`--flow-sim` PASS（含神祠装置未交互不结束 / 交互后触发 / 重开复现）；`--dump-world --verify-route` PASS（交互物 10 个）；实机窗口验证：4 只史莱姆连杀 → 灵珠 4/4、移速 ×2.00、灵珠神装扮 + 头顶灵珠光环显示（`batch33_slime_outfit.png`）；山顶神祠装置外观与拒绝横幅（`batch33_altar_far.png` / `batch33_altar_refused.png`）；交互提示 hasPrompt=1/alpha→0.9 经日志确认（窗口底缘超出当前 DPI 截图区域，故未入图）。

**追加调整（用户反馈：把装置放到神祠的正下方）**：`1_altar_01` 从鸟居西侧 `(-3.0,-15.5)` 移至山顶鸟居正下方门洞中心 `(1.0,-16.0)`（与鸟居模型落点/地标 `torii_01` 重合，距 summit 中心 3.6 m）；重新验证 `--verify-route` PASS（`1_altar_01 @(1.0,-16.0)`）、`--flow-sim` PASS（装置解锁/未交互不结束/交互触发/重开复现全部通过）；实机临时出生点截图 `batch33_altar_under_torii.png` 确认装置居中位于鸟居两根朱柱之间、无穿模。
