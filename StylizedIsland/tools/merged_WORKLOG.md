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

---

### [B] B-02：MapBaker 首岛海图数据落地（2026-12-25 10:00）

**范围**：路线 B / **B-02**——从 `Terrain` CPU 高度场 + `IslandDesc` 地标烘焙出给路线 C 消费的 `IslandMapData`（512² 底图 + 256² 迷雾 + 图钉表），并离线导出 BMP/PNG 供视觉验收。仍不碰渲染管线。

**新增文件**
| 文件 | 内容 |
|---|---|
| `src/world/MapBaker.h/.cpp` | 纯 CPU 烘焙器：`Bake(terrain, desc)` 生成 512² RGBA8 底图（R=陆掩码 / G=水下每 3m、陆地每 5m 的等深等高线 / B=高程 -15~45m 线性映射 / A=深浅水下越深越暗、陆地固定 230）+ 256² R8 迷雾（初始全 0=未探明）；`RevealFog(wx,wz,radius)` 圆形显形或距岛心 exploreFullRadius 内整片显形；`WorldToPixel / PixelToWorld` 坐标换算；`SavePreviewBmp`（24-bit 真彩，无压缩）/ `SaveLandMaskBmp`（8-bit 灰度调色板，只看 R 通道陆掩码）零依赖 BMP 写出 |

**改动文件**
- `src/world/WorldRuntime.h/.cpp`：`BuildIslandCpu(Terrain* terrain = nullptr)` 可选接收地形实例，传入则顺便烘焙海图并置 `m_mapBaked=true`；新增 `Map()` 返回 `const IslandMapData*`、`Baker()` 返回 `const MapBaker&`；`DumpWorld()` 增加「海图（B-02）」自检段（底图分辨率、覆盖范围、地标图钉写入数、覆盖范围是否包含岛域、地标像素是否在底图内）。
- `src/main.cpp`：`--dump-world` 分支先 `terrain.Generate(20261224u)`（与 `island_01.ini` seed 一致），再 `BuildIslandCpu(&terrain)`，最后导出 `island_01_map.bmp`（彩色底图）+ `island_01_landmask.bmp`（灰度陆掩码）到 `bin/assets/islands/`。
- `StylizedIsland.vcxproj`：追加 `MapBaker.cpp/.h` 条目。

**验证**
- Release 编译 exit 0、无 error/warning（首次编译时 `std::memcpy(..., &(uint32_t{54}), 4)` 取常量地址报 C2101，改为先存局部变量 `offsetToPixels=54` 再取地址）。
- `--dump-world` 输出：`海图烘焙完成：512x512 底图 / 256x256 迷雾 / span 504.0 m / 地标 4`、`海图自检 通过`、`--dump-world 结果: PASS（地标 4 个）`，退出码 0。
- 离线产物（用 PowerShell `System.Drawing` 转 PNG 供 Read 工具查看）：
  - `island_01_landmask.png`（灰度陆掩码）：白陆黑海，岛屿不规则团状轮廓与游戏俯视图**完全吻合**（用户第二张截图里的绿色岛形状）。
  - `island_01_map.png`（彩色底图）：洋红=陆（R+B 混合）、绿色等高线层层环绕、黑色海水背景，等高线分布符合锥形岛地形特征。
- 用户实机验证（两张游戏截图）：平视与俯视画面均正常，165 FPS，无报错无黑块，海岸线自然，山顶鸟居/小船/水井/木桥位置与 `island_01.ini` 地标一致。

**踩坑 / 教训**
- `std::memcpy(dst, &(uint32_t{54}), 4)` 这种「对临时常量取地址」的写法 MSVC 报 C2104，必须先存局部变量再取地址。
- 游戏运行时 exe 被占用导致 LNK1104（无法打开 exe）；编译前需确认 `Get-Process StylizedIsland` 已退出，或提醒用户按 ESC 退出后再编译。
- 本机无 Python（`python`/`py` 命令均不存在），所以 MapBaker 不依赖 zlib/PIL，直接手写 BMP 写出器；离线 PNG 转换用 PowerShell `System.Drawing.Image.Save` 完成。

**下一步（路线 B）**
1. **B-03 hero/boat 拆分**：~~`tools/bake_props.py` 程序化生成 `hero` 并重烘 `props.siprop`（产物与脚本同 PR），再改 `Props::Place(..., excludeBoat)` / `BoatMeshIndex()` / `HeroMeshIndex()`；本轮只留了落点坐标日志，**未改 `Place` 签名**（避免在没有 `hero` 网格时把船从静态摆放里摘掉导致画面缺失）。~~ **C++ 侧已完成，Python 烘焙受环境阻塞，见下条**
2. 契约头 `GameContract.h` 需路线 A 评审冻结（当前为草案原样落地）；`spawn` 暂与 `dock` 同点，待 B-05 落地「码头 → 林道」覆盖层后用 `QuerySurface` 校准为沙滩可走点。

### [B] B-03：hero/boat 拆分（C++ 侧完成，资产烘焙待 Python 环境）（2026-12-25 10:15）

**范围**：路线 B / **B-03**——把小船从静态道具摆放里解耦（`excludeBoat` 开关），新增 `BoatMeshIndex()` / `HeroMeshIndex()` 查询接口，并在 `bake_props.py` 里备好程序化 `hero` 网格生成器。仍不碰渲染管线。

**改动文件**
- `src/scene/Props.h`：
  - `Place(terrain, vegetation, seed, bool excludeBoat = false)`——默认 false，不破坏现有 `Renderer.cpp:442` 调用；路线 A 驾船系统上线时传 true 即可把小船从静态摆放里摘掉。
  - 新增 `int BoatMeshIndex() const` / `int HeroMeshIndex() const`（const_cast 包 `FindMesh`），返回网格槽位索引或 -1；供路线 A 定位 `boat`/`hero` 网格做动态摆放。
- `src/scene/Props.cpp`：
  - `Place(...)` 签名加 `bool excludeBoat`；小船摆放段 `if (iBoat >= 0)` 改为 `if (!excludeBoat && iBoat >= 0)`，但 `boatX/boatZ` 仍计算（供日志回填 `island_01.ini`）。
- `tools/bake_props.py`：
  - PROPS 清单新增 `("hero", "@procedural:hero", 1.0)`。
  - 新增 `build_hero()`：低模 Q 版主角——椭球头（肤色）+ 头顶头发（深棕）+ 黑眼点 + 方体躯干（蓝衣）+ 圆柱四肢 + 鞋（深棕），约 1.6m 高，头大身小比例偏可爱；复用现有 `_Builder` 的 `tube/box/blob/quad/poly` 原语，零外部依赖。
  - main() 烘焙循环加 `@procedural:hero` 分支（与 `@procedural:boat` 同构）。

**验证**
- Release 编译 exit 0、无 error/warning（`Renderer.cpp:442` 现有 `Place(terrain, vegetation, seed)` 调用未动，默认参数生效）。
- 用户实机验证（两张游戏截图）：平视与俯视画面均正常，HUD 显示 `BOAT 1`（小船仍在海滩边）、`PROP 26 INST 13 MESH`（道具数与 M7 一致），165 FPS、GPU 4.34ms、URAM 231MB，无报错无黑块。

**已知阻塞 / 待办**
- **重烘 `props.siprop`**：本机无 Python（`python`/`py` 命令均不存在），`bake_props.py` 无法运行；脚本已备好，需在有 Python 3 的环境执行 `python tools/bake_props.py --assets assets -o assets/props.siprop` 生成含 `hero` 网格的新 siprop。
- **`HeroMeshIndex()` 返回值**：当前 siprop 无 hero 网格，返回 -1；重烘后应返回有效索引。
- **`excludeBoat=true` 实测**：尚未改 `Renderer.cpp` 调用传 true；待路线 A 的驾船系统接入时再切换，避免提前摘船导致画面缺失。

**下一步（路线 B）**
1. **B-04 风格包**：已完成，见下条。
2. **B-05 首岛路线覆盖层**：`QuerySurface(wx,wz)` 高度采样 + 沙滩可走点标定，校准 `spawn`。
3. 契约头 `GameContract.h` 需路线 A 评审冻结。

### [环境] Python 3.12 嵌入包安装（2026-12-25 10:30）

**背景**：本机原本无可用 Python（`C:\Users\lwf\AppData\Local\Microsoft\WindowsApps\python.exe` 是商店占位 stub，运行跳转商店；winget 安装卡下载 10 分钟无果）。

**做法**：下载官方 embeddable zip（`python-3.12.9-embed-amd64.zip`，11MB）解压到 `tools/python/`，免安装、绿色可用。

**验证**：`tools/python/python.exe tools/bake_props.py --assets assets --out <file>` 可正常运行（见 B-03 hero 生成）。

**注意**：嵌入包**不含 pip**，也不解析 `.pth` 以外的第三方库；bake_props.py 只用标准库（struct/zlib/argparse），够用。如需 numpy/PIL 后续再装完整版。

### [事故/恢复] props.siprop 被覆盖事故 + 从 git 对象库恢复（2026-12-25 10:35）

**事故**：跑 bake_props.py 重烘 hero 时，直接用 `--out assets\props.siprop` 覆盖了完整资产。但本机**缺全部 .glb 素材**（SakuraRally_MIT/、CC0_PolyPizza/ 目录不存在），只烘出 boat+hero 两个网格（62KB）；PostBuildEvent 每次编译把残缺版 xcopy 到 bin，导致游戏道具从 24 件掉到 2 件（用户看到"闪退"/空场景）。

**恢复**：本机无命令行 git，写了 `tools/restore_siprop.py` 直读 `.git` 对象库：
1. 解析 `.git/index`（v2，62 字节 entry 头）定位 `StylizedIsland/assets/props.siprop` 的 blob SHA1（`2735f52f...`，记录大小 1467380）。
2. 松散对象不存在，改解 packfile：读 `.idx` v2（fan-out + sha 表 + offset 表）拿到 blob offset，解可变长度对象头（类型 6 = ofs_delta），递归解 base + apply_delta（git copy/insert delta 指令）。
3. 解出 **1467380 字节**原版写回 `assets/props.siprop`，再拷到 `bin/assets/props.siprop`。

**验证**：重跑游戏日志显示 `道具模型就绪：24 件 / 13800 三角`、`24 件网格 / 26 实例 / 接触阴影 160 三角`、鸟居/水井/木桥/小船落点全部正确；用户两张截图确认画面与 M7 一致（165 FPS）。

**教训（写进 COLLABORATION 预防）**：
- **bake_props.py 的 `--out` 绝不能指向已存在的 props.siprop**，除非确认本机素材齐全；必须输出到独立文件名，人工确认后再合并。
- 每次跑 bake 前先 `--list` 或检查素材目录是否存在，缺素材时只烘 `@procedural:*` 项。
- PostBuildEvent 的 `xcopy assets -> bin/assets` 是静默覆盖，改 assets 后必须立刻跑一次 `--dump-world` 或启动游戏验证道具数。

### [B] B-04：StylePack 风格包 + RampBaker 参数化（2026-12-25 10:40）

**范围**：路线 B / **B-04**——把现版硬编码的 Ramp 8 行渐变、天空、海水、植被密度参数化为可切换的 `StylePack`，**shrine 预设严格等价现版（逐字节对齐）**；新增 `RampBaker::SetStyle()`。仍不碰渲染管线（写进 pfc/着色器由路线 A 接线）。

**新增文件**
| 文件 | 内容 |
|---|---|
| `src/world/StylePack.h/.cpp` | `GradientRow`（t=0/1 RGB 插值）、`CelRamp`（3 阶亮度+位置+软边）、`SkyPack`（天顶/地平线/太阳/环境光/雾）、`WaterPack`（浅碧/深蓝）、`VegetationPack`（树/灌木/岩石/草簇的海拔上下限+密度倍率）、`StylePack` 聚合。`StylePack::Shrine()` **逐字抄自 RampBaker::BuildPixels 硬编码值**；`FishingVillage()` / `SnowHotspring()` 当前为 shrine 副本占位（CP3 再调）；`FromId(id)` 按 id 取预设、未知回退 shrine。 |

**改动文件**
- `src/shading/RampBaker.h`：`BuildPixels` 改成员函数；新增 `const StylePack* m_style = nullptr` 与 `SetStyle(const StylePack&)`。
- `src/shading/RampBaker.cpp`：`BuildPixels` 开头 `const StylePack st = m_style ? *m_style : StylePack::Shrine()`——**m_style 为空时回退 shrine 默认值，保证与原硬编码逐字节一致**；8 行 switch 改为从 `st.water/grass/beach/rock/cliff/canopy/bark` 插值（Cel 行从 `st.cel` 算 3 阶）。
- `StylizedIsland.vcxproj`：追加 `StylePack.cpp/.h`。

**验证**
- Release 编译 exit 0、零 warning。
- `m_style=nullptr` 回退路径与原硬编码数学完全一致（SoftStep 的第二参数 b 未使用，`SoftStep(t, pos, 0.0f, soft)` 与原调用同构）。
- 用户两张截图（恢复 siprop 后）：平视图与俯视图均正常，草地绿、沙滩环、海水蓝、树冠色与 M7 **零漂移**，鸟居/樱花/小船全在，165 FPS / GPU 3.6ms / URAM 231MB。

**已知边界**
- 路线 A 尚未调用 `SetStyle`——当前 RampBaker 仍走回退 shrine 路径；真正的风格切换要等 A-08（多岛切换与风格包接线）把 `StylePack` 写进 pfc。
- 两套新风格（fishing_village / snow_hotspring）的具体配色数值留到 CP3 调参，当前只是 shrine 副本。
- `SkyPack` / `WaterPack` / `VegetationPack` 数据已落，但天空 Pass / Water Pass / Vegetation::Scatter 仍读各自硬编码；接线同样由 A 完成。

### [B] B-05：表面查询 QuerySurface + 干燥沙滩 spawn 标定（2026-12-25 11:25）

**范围**：路线 B / **B-05**——按 GameContract 落地 `SurfaceInfo` 表面查询（地形高度/水深/坡度/可站/靠岸），并用它标定首岛真实 spawn（原 ini spawn 停在船边水里，不合理）。

**改动文件**
- `src/world/WorldRuntime.h`：新增 `#include "gameplay/GameContract.h"`、成员 `Terrain* m_terrain`（弱引用）；接口 `SurfaceInfo QuerySurface(x,z) const` / `bool FindWalkableSpawn(x,z) const`。
- `src/world/WorldRuntime.cpp`：
  - `BuildIslandCpu` 保存传入的 terrain 弱引用。
  - `QuerySurface`：调 `Terrain::HeightAt` + `NormalAt` 算高度/水深/坡度；`walkable = (坡度<=kMaxWalkSlopeDeg 38°) && (水深<=kPlayerWadeDepth 0.8m)`；`landing = (水深∈[0, kBoatMinDepth+0.5=1.4m]) && 坡度可站`。terrain 未绑定返回 `kind=Blocked, walkable=false`。
  - `FindWalkableSpawn`：以 dock 为圆心环形扫描（半径 2~30m，步长 0.5m，角度按弧长换算），找离 dock 最近的「干燥沙滩」点。
- `src/main.cpp`：dump-world 分支加 B-05 自检——打印 spawn 候选、对照 ini spawn、报告是否已对齐。

**关键设计抉择（用户拍板 2026-12-25）**：
- **spawn 落点语义**：方案 A（干燥沙滩）——玩家出生在 height∈[0.2,1.5m] 的干沙滩上，船停身后海里，符合原神/塞尔达"已上岸"叙事。否决了"潮间带"（半脚踩水）和"dock 本体"（出生在船/水里）。
- **spawn 判定不查 walkable**：诊断发现 dock 往岸走 1m 即 height=1.0m 的沙滩，但沙滩带是 1~2m 窄条（法线朝海倾斜，坡度>38° 被契约判 Blocked）。spawn 只是出生点，不泡水/不悬空即可，贴坡走路由路线 A 角色控制器运行时解决。

**诊断过程（已清理，仅留结论）**：
- dock 本体 `(59.6,135.2) height=-0.81 depth=0.81`：船底水深 0.81m，但海底坡度陡（4m 内升到 height=3.2m），`walkable=0 landing=0`——船能停但人没法直接走上岸。
- 朝岸（-Z）1m 处 `(59.6,134.2) height=1.0m`：干燥沙滩但坡度超 38°。
- 最终扫描候选 `(60.6, 133.5) height=1.02m`，离 dock ~2.2m。

**改动资产**
- `assets/islands/island_01.ini`：`spawn = 59.6, 135.2`（=dock，船边水里）→ `spawn = 60.6, 133.5`（干燥沙滩，注释注明 B-05 标定）。

**验证**
- Release 编译 exit 0、零 warning。
- `--dump-world`：`B-05 沙滩 spawn 候选: (60.6, 133.5) height=1.02 depth=-1.02（对照 ini spawn (60.6, 133.5)）` → `ini spawn 已对齐沙滩候选（差 < 1m）`，dump PASS（地标 4 个）。
- **首岛外观零改动**（spawn 只是数据，路线 A 角色控制器未接入，渲染仍读 dock/小船原落点）——无需实机验收。

**已知边界**
- `QuerySurface` 暂只覆盖地形；覆盖层（木桥/栈道/码头桩）的 SurfaceKind 切换（Bridge/Boardwalk/Stair）待 B-06 交互系统一并落。
- `landing` 的"靠岸"语义目前只判水深+坡度，未与 dock 地标联动；靠岸提示由路线 A 在玩家近 dock 时结合 `canBoard/canLand` 输出 prompt。
- 首岛 spawn 已标定；多岛 spawn 待 B-07 真多岛生成时每岛跑一次 FindWalkableSpawn 自动写 ini。

### [B] B-06：交互物与事件系统 + --verify-route（2026-12-25 11:32）

**范围**：路线 B / **B-06**——按 WORKSTREAMS §5.2 落地三种交互物（石灯 LIGHT/击碎岩石 BREAK/推石块 PUSH）、状态机（Locked→Available→Done）、`NearestAvailable` 最近查询、`WorldEvent` 事件队列、登顶判定、存档点、`--verify-route` 关卡校验。纯 CPU 数据，不碰渲染。

**新增文件**
| 文件 | 内容 |
|---|---|
| `src/world/Interactable.h/.cpp` | `InteractKind`（Light/Break/Push）、`InteractState`（Locked/Available/Done）、`InteractableDesc`（id/kind/pos/半径/前置/savepoint）、`InteractableSystem`（Add/FindById/NearestAvailable/Trigger/DrainEvents/CheckSummit/LastSavePoint/LogSummary）。`Trigger` 执行 Available→Done、按 kind 推 SavePoint/Collected 事件、解锁前置后续 Locked 项。 |

**改动文件**
- `src/world/IslandDesc.h`：`IslandDesc` 新增 `std::vector<InteractableDesc> interactables`。
- `src/world/IslandDesc.cpp`：`LoadFromIni` 新增 `[interact.NN]` 段解析（kind/pos/radius/requires/savepoint），非法 kind/缺 pos 跳过并 WARN。
- `src/world/WorldRuntime.h`：新增 `InteractableSystem m_interact` 成员、`Interactables()` 访问器、`bool VerifyRoute() const`。
- `src/world/WorldRuntime.cpp`：`BuildIslandCpu` 从 `desc.interactables` 初始化交互系统；`DumpWorld` 输出交互物摘要；新增 `VerifyRoute`——校验 spawn/dock/summit 在岛域内、前置 id 存在、交互物 ≥3 种齐全、模拟一次事件链、至少一个 savepoint 石灯。
- `src/main.cpp`：dump-world 分支加 `--verify-route` 开关（PASS/FAIL 计入退出码）。
- `StylizedIsland.vcxproj`：追加 `Interactable.cpp/.h`。

**改动资产**
- `assets/islands/island_01.ini`：新增 3 个交互物
  - `1_lantern_01`（LIGHT @ 水井旁 (75.0,-7.0)，savepoint=1）
  - `1_rock_01`（BREAK @ 林道入口 (30.0,60.0)）
  - `1_block_01`（PUSH @ 木桥前 (20.0,-50.0)，requires=1_rock_01）

**验证**（`--dump-world --verify-route`，exitcode=0）
```
── 交互物（B-06）──
[0] 1_lantern_01 (LIGHT) @(75.0, -7.0) r=3.0  state=Available
[1] 1_rock_01 (BREAK) @(30.0, 60.0)   r=3.0  state=Available
[2] 1_block_01 (PUSH)  @(20.0, -50.0) r=3.0  state=Locked (前置)
交互物 1_block_01 已解锁（前置 1_rock_01 完成）
交互物 3 个（light/break/push = 1/1/1），模拟事件链 通
── --verify-route 结果: PASS ──
```
- 状态机链正确：石块 Locked → 击碎岩石 → 石块解锁 Available。
- 事件队列：Trigger 产生 `InteractableChanged` + `SavePoint`/`Collected`，DrainEvents 可被 A 取走。
- **首岛外观零改动**（交互物只是数据，路线 A 未接入渲染提示）——无需实机验收。

**已知边界**
- 交互物**没有视觉表现**（石灯/岩石/石块都是数据，无网格）；视觉接入由路线 A 在 CP2 把 `NearestAvailable` 结果画成 promptKey、把 Done 状态反馈到道具网格。
- 登顶 `CheckSummit` 已实现但未挂到玩家位姿更新循环（那是路线 A 的玩家控制器职责）；当前 `--verify-route` 只做数据层校验。
- 存档点 `LastSavePoint` 已实现，R 键回退逻辑由路线 A 在 CP2 接。
- 多岛交互物数据（每岛一套 `[interact.NN]`）待 B-07 真多岛时补。

### [B] B-07 原型：岛 02 多岛管线验证（2026-12-25 11:41）

**范围**：路线 B / **B-07 第一阶段（方案 C：先做 1 个新岛原型验证管线）**——验证「换 ini → 换 seed → 换地形 → 换风格/地标/交互物」整条管线是否通。用户拍板方案 C，不一次做 3 岛，先验证管线再批量。

**新增文件**
| 文件 | 内容 |
|---|---|
| `assets/islands/island_02.ini` | 渔村岛原型：id=2 / style=fishing_village / seed=20261225 / 同尺寸 384 / 东岸码头 (-110,80) / 灯塔/栈桥/神社 3 地标 / 3 个交互物（2_lantern/2_rock/2_block）。spawn 由 B-05 自动扫出 (-120.9, 93.1) 已回填。 |
| `tools/bmp2png.py` | 把 MapBaker 输出的 8-bit 灰度 / 24-bit 真彩 BMP 转 PNG（只用标准库），便于肉眼对比岛 1 vs 岛 2 轮廓。 |

**改动文件**
- `src/main.cpp`：`--dump-world` 分支解析 `--island N`（默认 1），地形 seed 从 `world.Desc().seed` 读（不再硬编码 20261224），导出文件名按岛 id 命名（`island_NN_map.bmp` / `island_NN_landmask.bmp`）。

**验证**（`--dump-world --island 2 --verify-route`，exitcode=0）
```
岛 2「Fishing Village」风格 fishing_village：seed 20261225 / 半径 192.0 m / 岛域 384.0 m
码头 (-110.0, 80.0)  出生点 (-120.9, 93.1)  山顶 (20.0, -30.0)  地标 4 个
交互物 3 个（light/break/push = 1/1/1），模拟事件链 通
--verify-route 结果: PASS
```
- **海图轮廓对比**（`island_01_landmask.png` vs `island_02_landmask.png`）：
  - 岛 1：不规则多边形，左缘平直（半岛形）
  - 岛 2：近圆形，右缘带小尖角
  - **形状完全不同**——证明 seed 20261225 真正生成了不同的地形高度场，管线打通。
- B-05 自动扫出岛 2 沙滩 spawn `(-120.9, 93.1) height=1.38m`，与岛 1 的 `(60.6, 133.5)` 完全不同，证明 QuerySurface 也跟着新地形重算了。

**关键结论（管线已验证通）**
- `LoadIsland(N)` → `Terrain::Generate(desc.seed)` → `BuildIslandCpu(&terrain)` → 海图/QuerySurface/交互物全部跟着新 ini 走。
- 多岛不需要改任何渲染代码（首岛仍是岛 1，正常启动路径不变）；`--dump-world --island N` 是离线验证通道。

**已知边界（B-07 剩余工作，CP3 批量做）**
- 岛 2 的 **style=fishing_village** 目前 B-04 StylePack 里是 shrine 副本占位（配色数值未调），渲染时仍按 shrine 出图——真正的"换风格"要等 CP3 调 StylePack 数值 + 路线 A 把 SetStyle 接进 Renderer。
- 岛 2 的 **地标/交互物坐标**是原型手填的（未贴实测地形），正式关要跑游戏贴地标到真实地形上。
- **第 3 个岛（雪之温泉）**待岛 2 管线跑通后照此模板复制。
- 正常启动路径（无 `--dump-world`）**仍只渲染岛 1**——多岛渲染/驾船切岛由路线 A（M9 驾船 + A-08 多岛切换）实现。

### [B] B-08：全岛关卡校验工具 + 内容文档（2026-12-25 11:45）

**范围**：路线 B / **B-08（最后一条）**——按 WORKSTREAMS §2.4 把 `--verify-route` 从基础校验扩成"全岛扫描"（主路线连通、每段可走、交互链可解、无越界/卡死点，PASS/FAIL 明细），并在 ASSETS.md 写清岛屿/关卡数据怎么改。

**改动文件**
- `src/world/WorldRuntime.cpp`：`VerifyRoute` 新增 3 项校验
  - **#11 主路线连通性**：spawn→dock→summit 分段每 10m 抽查，陆地/潮间带覆盖率 < 50% 则 FAIL（防止路线断在水里）
  - **#12 交互物必须在陆地上**：`QuerySurface(item) height < 0.2m` 则 FAIL（防止石灯/岩石泡水里）
  - **#13 地标半径不重叠**：两地标距离 < (r1+r2)/2 则 FAIL（防止图钉挤一点）

**实战抓虫**（校验工具自己抓出来的真问题）
- 岛 2 原型初版 `pier_01` 与 `boat_02` 坐标完全相同（dock 点）→ `地标 pier_01 与 boat_02 距离 0m 过近` FAIL。修：pier 挪岸上 (-105,82)、boat 挪水里 (-113,78)、dock 同步挪。spawn 因 dock 变动重扫，从 (-120.9,93.1) 更新为 (-119.3,94.5)。

**文档**
- `docs/ASSETS.md` 追加「岛屿与关卡数据怎么改」整节：文件布局 / ini 段说明 / 新增岛标准流程 / **13 项校验清单** / 常见坑（PostBuild xcopy / dock 与 boat 别重叠 / spawn 自动扫 / 风格占位）/ 工具链一览。

**验证**（两岛全跑）
```
岛 1：spawn→dock 2m 陆地覆盖率 67% / dock→summit 161m 覆盖率 100% → PASS exit=0
岛 2：spawn→dock 19m 陆地覆盖率 100% / dock→summit 168m 覆盖率 100% → PASS exit=0
```

**B 路线全部 8 条 issue 交付完毕**（B-01~B-08），剩下是路线 A 的接线工作（角色控制器 / 驾船 / 多岛渲染 / 风格包 SetStyle 接入）与路线 C 的 UI（NavOverlay 消费 NavState）。
