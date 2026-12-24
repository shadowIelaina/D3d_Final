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

