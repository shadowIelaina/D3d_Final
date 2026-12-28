# 主角模型与动画接入计划（KayKit Knight · 详案）

> 状态：**✅ 已全部落地（2026-12-29 02:30，H-01 ~ H-09）**，实施记录与验证见 `STATUS.md` 三·二十一｜对应 `ROADMAP_V2.md` 排期阶段 **P1.5（H-01 ~ H-09）**
> 落地口径差异（以实际实现为准）：`PerFrameConstants` 是 **640 → 672 B**（V-27 已先把 624 加到 640）；`hero.sihero` 实际 **15.97 MB / 88 帧**；动画标记没有进共享 `VSInput`，而是**主角单开一套 `VSMainHero` / `VSOutlineHero` 入口 + 3 套 Hero PSO**（因为 `CollectiblePass` 复用 `Prop.hlsl` 的 `VSMain`，改共享签名会让它 `E_INVALIDARG`）。
> 模型决定：**使用 KayKit Adventurers 1.0 · Knight，原版完整外观，不改模型、不改配色**（即 `.workbuddy/hero_candidates/preview_knight.png` 左半三姿态）。休闲版（去头盔/披风/武器，右半）仅作为 `bake_hero.py --variant casual` 备选开关保留，切换不需要改引擎代码。

---

## 0. 一页速览

| 项 | 结论 |
|---|---|
| 用什么模型 | `Knight.glb`（CC0，7024 顶点 / 6952 三角 / 41 骨 / 76 段动画 / 1024² 调色板贴图） |
| 用哪些件 | 6 个蒙皮件（身/头/双臂/双腿）+ 4 个刚体挂件（头盔、披风、右手 `1H_Sword`、左手 `Spike_Shield`）；隐藏 5 个重复备选件（`2H_Sword`、`1H_Sword_Offhand`、其余 3 面盾）→ **5227 顶点 / 5432 三角** |
| 用哪些动画 | 循环：`Idle` / `Walking_A` / `Running_A`；一次性：`Interact` / `1H_Melee_Attack_Chop` / `Cheer`。12 fps 采样，共 **88 帧** |
| 怎么做动画 | **离线逐帧烘焙顶点动画**：`tools/bake_hero.py` → `assets/hero.sihero`；顶点着色器从 StructuredBuffer 取「A/B 两姿态各两帧」混合。蒙皮、镜像、配色、脚底对齐全部离线算完，运行时只查表 |
| 引擎改动面 | `Prop.hlsl` 三个入口（主/描边）+ `ShadowDepth.hlsl` + `PropPass` 两个根签名加根 SRV + `RootSignatureBuilder::AddRootSrv` + `PerFrameConstants` 末尾加 2 个 float4（624→656 B） + 新纯逻辑类 `HeroAnim` + `Props::LoadHero` |
| 资产体积 | `hero.sihero` ≈ **16.6 MB**（5227 × 88 帧 × 36 B + 静态色/索引），入库存档；VRAM +≈17 MB（预算 1.5 GB） |
| 运行开销 | 角色仅 5432 三角，VS 多 4~8 次缓冲读；GPU 增量 < 0.05 ms | 
| 工期 | **H-01~H-09 共 2.5~3 人日**；H-01~H-06 不依赖其他路线，H-07 依赖 V-11（交互触发）与 V-15（通关结算） |
| 顺手修掉的 bug | `Props::Place()` 清空了 `hero` 的动态实例（`Props.cpp:427-431`），合并后的 main 里**主角大概率根本不渲染**，见 §2.2，H-04 第一步修 |

---

## 1. 范围

**做**
- 替换 `Props::AppendHeroMesh()` 的程序化 Q 版占位，换成 KayKit Knight（原版外观）。
- 模型离线烘焙：调色板贴图 → 顶点色；6 段动画 → 逐帧顶点位置/法线/描边平滑法线；镜像到左手系并统一尺寸。
- 引擎：hero 网格加载、动画缓冲上传、主通道 / 背面描边 / 阴影三个 pass 共用同一动画姿态、姿态双混合（交叉淡入）。
- 动画状态机：Idle / Walk / Run 循环 + 交互 / 挥砍 / 欢呼一次性动作；上下船隐藏沿用现有逻辑。
- 离线验证工具：烘焙拼图（`bake_hero.py --sheet`）、无窗口资源校验（`--hero-check`）、状态机时间线（`--anim-sim`）。
- 文档与许可入库。

**不做**
- 不做运行时 GPU 骨骼蒙皮（选型理由见 §3）。
- 不接跳跃 / 受击 / 死亡 / 坐下 / 游泳（模型有这些动画，不烘焙）。
- 不做 NPC、多角色、换装、IK 脚部贴地、表情。
- 不改模型造型与配色（用户已定"不用改"）；不做手绘内线 / 斜排线（ROADMAP_V2 Tier 3 已排除）。"抽帧"只留一个默认关闭的 `--anim-hold` 风格开关。

---

## 2. 现状与要先处理的三个问题

### 2.1 现有主角（程序化占位）

- `src/scene/Props.cpp:270-323 Props::AppendHeroMesh()`：`HeroBuilder` 用盒/柱/球/锥拼的 Q 版小人，**298 三角**；顶点布局 `PropVertex`（位置 12 + 法线 12 + 顶点色 16 + extra 8 = 48 B），**无 UV、无贴图、无骨骼**。
- 约定：脚底 `y=0`、面朝 `+Z`、局部高 1.34 m；`Renderer.cpp:512` 传 `scale=1.2` → 1.61 m（对齐 `kPlayerHeight = 1.60`）；`inst.outline = 0.5`（墨线宽 = `0.022 × 0.5 × 1.2 ≈ 1.32 cm`）。
- 三个绘制入口默认顶点静止：
  - 主通道 `Prop.hlsl VSMain`：`PropLocalMotion(position*scale)` → `PropRotateY(yaw) + instPos`；
  - 描边 `Prop.hlsl VSOutline`：沿 `input.normal` 外扩 `0.022*instOutline` 后走同样变换（背面壳，`CULL_FRONT`，不写深度）；
  - 阴影 `ShadowDepth.hlsl VSMainInstanced`：只做缩放 + 绕 Y 旋转 + 平移，根常量仅 `lightViewProj`（`b0` 16 个 32-bit）。
  **这三个地方必须一起读动画数据，否则角色动了影子/描边不动。**
- `PropInstance` 48 B 里有 3 个未用的 `pad0/pad1/pad2`（偏移 36/40/44），可把 `pad0` 改名 `anim` 当动画标记（0 = 静态道具，1 = 查动画表），**不改 48 B 布局、不影响任何现有道具**。

### 2.2 静态核对发现的现存 bug（H-04 第一步修）

`Renderer.cpp:84-85`：`m_props.Load(...)` 成功后立刻 `m_props.Place(...)`。
- `Props::Load()` 末尾调用 `AppendHeroMesh()`，追加 `hero` 网格并放入 1 个隐藏实例（`scale=0`）。
- `Place()` 开头对所有 mesh 执行 `m.instances.clear()`（`Props.cpp:427-431`），**刚加上的 hero 实例被一起清掉**。
- `CreateGpu()` 对 `instances.empty()` 的网格跳过（`Props.cpp:887`），`UpdateHeroInstance()` 又因 `instances.empty()` 直接 `return false`（`Props.cpp:330`）。

→ 结论：**合并后的 main 中主角不会进入绘制列表（待在实机确认）**。修复：`Place()` 清扫时跳过名为 `"hero"` 的网格并重新补一个隐藏实例；日志打印 hero 实例状态。

### 2.3 管线约束（方案必须绕开的）

- `PropVertex` 48 B 被 `Props.h static_assert` / `Prop.hlsl` / `PropPass` 输入布局三处锁死 → **不给所有道具加字段**；动画走"实例标记 + 顶点着色器查表"，顶点布局不变。
- 着色器运行时 DXC 编译（`bin/shaders/` 由构建拷贝），**构建阶段不检查 HLSL 语法** → 着色器改动必须认真静态检查 + 实机验证。
- `RootSignatureBuilder` 目前只有 `AddRootConstants / AddRootCbv / AddSrvTable / AddStaticSampler`，缺 `AddRootSrv`（约 6 行补齐）。
- `PerFrameConstants` 现 624 B（`FrameConstants.h` 有逐字段 `static_assert`），末尾加 2 个 `float4` → 656 B；`shaders/common/SharedTypes.h` 与 `docs/COLLABORATION.md` 的常量偏移表同步更新。
- 道具体系没有 UV/贴图：KayKit 的 1024² 调色板贴图在前端"顶点色"体系里溶解为**逐顶点 albedo**（按 UV 最近邻取 sRGB 字节 / 255，直接当显示色，与现有道具同空间，不做 gamma 转换）。

---

## 3. 方案选型：逐帧烘焙顶点动画 vs 运行时 GPU 蒙皮

| 维度 | A. 运行时 GPU 蒙皮 | **B. 离线逐帧烘焙顶点动画（选它）** |
|---|---|---|
| 数据 | 骨矩阵调色板（41 骨 × 帧 < 0.1 MB）+ 每顶点 JOINTS/WEIGHTS（要加顶点属性） | `hero.sihero` ≈ 16.6 MB（逐帧位置/法线/平滑法线） |
| 引擎复杂度 | 新顶点布局、附加顶点流、LBS、逆绑定、额外 PSO、法线变换，**描边还要单独做平滑法线通道** | 只改"位置/法线从哪来"：3 个 VS 查同一张表；描边直接用烘焙好的平滑法线 |
| 多 pass 一致 | 主/描边/阴影各写一遍蒙皮，易漂移 | 同一缓冲、同一函数，天然一致 |
| 离线可验证 | 难（本环境不能启动 D3D12 GUI） | **容易**：Python 把 `sihero` 独立读出来画拼图即可验证，这是本环境下的决定性因素 |
| 运行时成本 | 最低（每顶点 4 次矩阵乘） | 5432 三角，每顶点 4~8 次缓冲读，可忽略（< 0.05 ms） |
| 体积 | < 0.5 MB | 16.6 MB（显存预算余量 > 1.3 GB） |
| 扩展性 | 加角色/换装便宜 | 多角色/多皮肤时线性涨，需重烘 |

**结论：B。** `hero.sihero` 格式与 `Props::LoadHero` 接口保留，将来角色变多再评估迁移到 A。

---

## 4. 资产事实（已解析 `Knight.glb`）

- 15 个 mesh 节点 / 7024 顶点 / 6952 三角 / 1 材质 `knight_texture`（1024×1024 PNG 平涂调色板）/ 1 骨架 `Rig`（41 关节）/ 76 段动画（**全部 LINEAR 插值**，每段 87~123 条 TRS 通道）/ 场景根 `Rig`。
- 分件：
  - **蒙皮件**（带 `JOINTS_0 / WEIGHTS_0`）：`Knight_Body`、`Knight_Head`、`Knight_ArmLeft`、`Knight_ArmRight`、`Knight_LegLeft`、`Knight_LegRight`；
  - **刚体挂件**（无蒙皮，来自节点层级）：`Knight_Helmet` ← `head`、`Knight_Cape` ← `chest`、`1H_Sword` / `2H_Sword` ← `handslot.r`、`Spike_Shield` / `Badge_Shield` / `Rectangle_Shield` / `Round_Shield` / `1H_Sword_Offhand` ← `handslot.l`。
- **外观筛选**（`bake_hero.py` 内的 `KEEP / HIDE` 常量）：
  - 默认（原版，= `preview_knight.png` 左半）：保留以上 6 蒙皮件 + `Knight_Helmet` + `Knight_Cape` + `1H_Sword` + `Spike_Shield`；隐藏重复备选件 `2H_Sword`（545v/412t）、`1H_Sword_Offhand`（359/300）、`Badge_Shield`（285/262）、`Rectangle_Shield`（286/262）、`Round_Shield`（322/284）。
  - 筛选后：**5227 顶点 / 5432 三角**。
  - `--variant casual`（= `preview_knight.png` 右半）：在默认基础上再隐藏 `Knight_Helmet`、`Knight_Cape`、`1H_Sword`、`Spike_Shield`。
- **选用动画**（`KEEP_CLIPS`；帧数：循环段 `round(dur×12)`，一次性段 `round(dur×12)+1` 含末帧）：

| glTF 动画名 | 时长 s | 帧数 @12fps | 循环 | 触发 / 用途 |
|---|---|---|---|---|
| `Idle` | 1.067 | 13 | 是 | `speed < 0.2 m/s` 待机 |
| `Walking_A` | 1.067 | 13 | 是 | `0.2 ≤ speed < 5.2` 走 |
| `Running_A` | 0.800 | 10 | 是 | `speed ≥ 5.2`（Shift 跑） |
| `Interact` | 1.300 | 17 | 否 | 点灯 / 推石块 / 上下船 / 通用交互（V-11 交互成功后） |
| `1H_Melee_Attack_Chop` | 1.067 | 14 | 否 | 击碎岩石（V-11 的 `Break` 类交互） |
| `Cheer` | 1.667 | 21 | 否 | 登顶通关（V-15 `Cleared`，镜头环绕时播完） |
| **合计** | — | **88** | — | 5227 × 88 × 36 B = **16.56 MB** |

  - 其余 70 段（跳跃、受击、死亡、坐下、拾取、施法…）不烘焙；`PickUp` 与 `Interact` 同为 1.3 s 先共用。
- **材质参数**：全部顶点 `color.a = 0`（Ramp 第 0 行 Cel 三阶）；`extra = (0.80, 0.0)`（粗糙度 / 不自发光）。铠甲与布同材质，如需金属更亮可后续按调色板色域分区调 `roughness`，不在首版范围。

---

## 5. 数据格式 `assets/hero.sihero`

小端；C++ 在 `Props.h` 放常量与 `static_assert`，Python 在 `bake_hero.py` 镜像同一份说明（与 `props.siprop` 同风格：magic + version + count）。

| 偏移 | 类型 | 字段 | 说明 |
|---|---|---|---|
| 0 | char[8] | magic | `"SIHERO1\n"` |
| 8 | u32 | version | 1 |
| 12 | u32 | vertexCount | 5227 |
| 16 | u32 | indexCount | 16296（5432 × 3） |
| 20 | u32 | frameCount | 88 |
| 24 | u32 | clipCount | 6 |
| 28 | u32 | flags | 0 |
| 32 | — | 保留到 64 B | 以后扩展（脚部接地高度曲线等） |
| 64 | Clip[6] | 动画段表 | `Clip { char name[24]; u32 firstFrame; u32 frameCount; f32 fps; u32 loop; f32 duration; u32 pad; }` = 44 B |
| 328 | f32[3] ×2 | bboxMin / bboxMax | 归一化后的包围盒（脚底 y=0、高 1.60） |
| 352 | u32[indexCount] | indices | 已按引擎左手系翻转绕序 |
| ... | f32[4] × N | colors | `rgb = albedo`（调色板采样），`a = 0`（Ramp 行号） |
| ... | f32[2] × N | extra | `roughness, emissive` |
| ... | f32[3] × frames × N | positions | 帧主序 `pos[(f*N + v)*3 + c]`，米，角色局部空间 |
| ... | f32[3] × frames × N | normals | 着色法线（逐帧蒙皮后归一化） |
| ... | f32[3] × frames × N | smoothNormals | **描边专用**平滑法线：逐帧把重合顶点位置按 1 mm 量化分组求平均再归一化，inverted-hull 不裂缝 |

- `N = vertexCount = 5227`，`frames = frameCount = 88`。
- 大小：头/表 ≈ 0.35 KB + 索引 65 KB + 静态色/extra 125 KB + 动画 `88 × 5227 × 36 = 16.56 MB`。
- 自检（bake 末尾 + `--hero-check` 运行期都查）：文件长度 == 计算长度；magic/version/count 合理；bbox 高度 ∈ [1.58, 1.62] 且 `min.y ≈ 0`；抽样法线长度 ∈ [0.99, 1.01]。
- **GPU 侧布局**：只把 `positions / normals / smoothNormals` 三段连续拷成一块 `StructuredBuffer<float3>`（`frameCount × 3 × N` 个 float3，16.56 MB），寻址 `gHeroAnim[(f * 3 + k) * N + v]`，`k = 0/1/2` 分别位置/着色法线/平滑法线。色/extra/索引仍走原 `PropVertex` 顶点缓冲与 `PropDrawData` 索引缓冲（48 B 顶点布局不变，位置/法线字段填 rest 值仅供无动画兜底）。

---

## 6. 烘焙脚本 `tools/bake_hero.py`

- 输入源：`tools/hero_src/Knight.glb`（从 `.workbuddy/hero_candidates/` 拷入仓库，3.66 MB，CC0）；许可抄到 `assets/licenses/KayKit_Adventurers_LICENSE.txt`。
- 依赖：Python ≥ 3.10 标准库（`struct/json/zlib/math`）即可完成烘焙；`--sheet` 拼图用 Pillow，缺失时跳过并提示。

流程：
1. 读 GLB（JSON + BIN；chunk 类型判断用 `ctype[:3] == b'BIN'`，沿用之前探针的修正）。
2. 节点树：本地 TRS（缺省 identity）；逐帧按动画通道求全局矩阵（平移/缩放线性插值，旋转四元数归一化 lerp / slerp；`interpolation` 非 `LINEAR` 直接报错退出）。
3. 蒙皮件：`skinMatrix[j] = inv(meshNodeGlobal) · jointGlobal[j] · inverseBind[j]`；逐顶点 LBS（≤4 影响、权重归一化）；法线用旋转 3×3 部分变换后归一化。
4. 刚体挂件：直接用挂点节点的全局矩阵变换。
5. **坐标转换（关键）**：`x = -x`（把 RH 模型镜像进 LH 引擎、保持面朝 `+Z`，**左右手不互换**：剑仍在右手、盾仍在左手）；每个三角形索引 `(i0, i2, i1)` 翻转绕序。`--sheet` 必须核对剑/盾左右与原预览一致。
6. **归一化**：以 `Idle` 第 0 帧包围盒为准，统一缩放 `1.60 / (maxY - minY)`，平移使脚底 `y = 0`、XZ 包围盒中心在原点。因此引擎侧 hero 实例 **`scale` 由 1.2 改为 1.0**，`inst.outline` 由 0.5 改 **0.6**（世界墨线宽 `0.022×0.6 = 1.32 cm`，与旧值一致）。
7. 顶点色：解 PNG（zlib + unfilter 或 Pillow），按 `TEXCOORD_0` 最近邻取色（平涂格子，避免混色）；`extra = (0.80, 0)`。
8. 逐帧采样：按 §4 表每段取 `frames` 帧（`t = i/(frames-1) × dur` 用于一次性段；循环段 `t = i/fps`，末帧之后由播放端直接绕回第 0 帧，因为 `t = dur` 与 `t = 0` 同姿态）；`firstFrame` 顺序累加。对每帧：整套蒙皮 → positions / normals；再算平滑法线：该帧位置按 1 mm 量化做哈希分组，组内原始法线求平均后归一化。
9. 写出 `assets/hero.sihero`，打印统计：顶点/三角/帧数/字节数/bbox/法线单位长度通过率/`SI_HERO_VERT_COUNT` 应为多少（写死宏在 `HeroAnim.hlsl`）。
10. `--sheet <png>`：**只读刚写出的 `hero.sihero`**（不经过 glb），正交投影 + 简单 Lambert 上色，画 8 个代表帧（Idle f0 正面、Walk f3 / f6 侧面、Run f2、Interact f8、Chop f5、Cheer f10、背面 3/4），供与 `preview_knight.png` 并排目检——同时验证"序列化→反序列化"没写错字节。

```powershell
python tools/bake_hero.py --src tools/hero_src/Knight.glb --out assets/hero.sihero `
       --sheet ..\.workbuddy\hero_candidates\bake_sheet.png
python tools/bake_hero.py --src tools/hero_src/Knight.glb --out assets/hero.sihero --variant casual   # 备选外观
```
耗时：纯 Python 逐帧 LBS 约 20~60 s（一次性，产物入库，运行时不依赖 Python）。

---

## 7. 引擎改动清单

| 文件 | 改动 | 说明 |
|---|---|---|
| `src/core/RootSignatureBuilder.h/.cpp` | 新增 `AddRootSrv(uint32_t shaderRegister, D3D12_SHADER_VISIBILITY, uint32_t space = 0)` | `D3D12_ROOT_PARAMETER_TYPE_SRV`，约 6 行 |
| `src/render/FrameConstants.h` + `shaders/common/SharedTypes.h` | `PerFrameConstants` **末尾**追加 `float4 heroAnim0; float4 heroAnim1;` → 656 B；补 `offsetof == 624 / 640`、`sizeof == 656` 断言 | `heroAnim0 = (idxA0, idxA1, fracA, idxB0)`，`heroAnim1 = (idxB1, fracB, mix, 0)`；`idx` 为绝对帧号（CPU 已处理循环环绕与钳制）；`mix=0` 时只用 A 姿态 |
| `src/scene/Props.h/.cpp` | ① 新增 `LoadHero(const std::wstring& path)`：读 `hero.sihero`（版本/长度校验）→ 替换 `hero` 网格的顶点（色/extra 有效，位置/法线填 rest 首帧）、索引、bbox，并保存动画缓冲 `std::vector<float>`（float3 连续）；失败/缺失则保留 `AppendHeroMesh()` 程序化兜底并 `LogWarn`；② **`Place()` 清空循环跳过 `"hero"` 网格并重补隐藏实例（修 §2.2 bug）**；③ `CreateGpu()` 上传动画缓冲（`D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE`），暴露 `HeroAnimGpuAddress()` / `HeroAnimLoaded()`；`DestroyGpu()` 释放；④ `PropInstance.pad0` 改名 `anim`（`static_assert(sizeof == 48)` 不变），hero 实例 `anim = 1`、`pad1/pad2` 不用 | 静态 VB 仍 48 B；动画缓冲不参与 PSO 输入布局；设备丢失重建走 `CreateGpu()` 自然恢复 |
| `shaders/common/HeroAnim.hlsl`（新） | `#define SI_HERO_VERT_COUNT 5227`；`StructuredBuffer<float3> gHeroAnim : register(t3);`；`HeroPose SampleHeroPose(uint vid, float4 a0, float4 a1, uint n)`：读 A0/A1/B0/B1 四帧 × 位置/法线/平滑法线，A、B 各自按 `frac` 线性插值，再按 `mix` 混合 | `Prop.hlsl` 传出 `gFrame.heroAnim0/1`；`ShadowDepth.hlsl` 传根常量里的 `b1` 值；同一份函数 → 三 pass 姿态严格一致；`n` 传 `SI_HERO_VERT_COUNT` |
| `shaders/Prop.hlsl` | ① `VSInput` 增 `float instAnim : INSTANIM;`、`uint vid : SV_VertexID;`；② `VSMain`：`instAnim>0.5` 时 `lp = p.pos`、`ln = p.nrm`、`sn = p.snrm`，否则原路径；`PropLocalMotion`（hero 的 bob/sway=0，原样通过）、`PropRotateY(yaw)+instPos` 不变；`PSMain` 的 `if (dot(N,V)<0) N=-N` 保留；③ `VSOutline`：`instAnim>0.5` 时 `lp = p.pos + p.snrm * width`，否则 `input.position + input.normal * width`（`width = 0.022 * instOutline`），再乘 `instScale` | 静态道具走原分支，零回归 |
| `shaders/ShadowDepth.hlsl` | ① `VSInstancedInput` 增 `float instAnim : INSTANIM;`、`uint vid : SV_VertexID;`；② 新 `cbuffer HeroAnimConstants : register(b1) { float4 heroAnim0; float4 heroAnim1; };`；③ `instAnim>0.5` 时位置取 `SampleHeroPose(...).pos`，否则原路径 | 阴影轮廓随动作/交叉淡入一致 |
| `src/passes/PropPass.h/.cpp` | ① 主/描边根签名（共用 `m_rootSignature`）追加根 SRV 参数（index 2，`t3`，`VERTEX`），`Render()` 尾部 `SetGraphicsRootShaderResourceView(2, props.HeroAnimGpuAddress())`（未加载时绑一个哑地址或 `anim` 全 0 不触发采样——建议 hero 加载失败时 `anim=0`，保证不读空地址）；② 阴影根签名（`m_shadowRootSignature`）追加 `AddRootConstants(1, 8, VERTEX)`（= `heroAnim0/1`）与 `AddRootSrv(3, VERTEX)`，`RenderShadow()` 增参 `const float4& a0, const float4& a1`（或从 `Props` 读）并 `SetGraphicsRootShaderResourceView(3, ...)` + `SetGraphicsRoot32BitConstants(1, 8, ...)`；③ 主 PSO 与阴影 PSO 输入布局追加 `{"INSTANIM", 0, DXGI_FORMAT_R32_FLOAT, 1, 36, PER_INSTANCE_DATA, 1}`；接触阴影 PSO 布局不变 | 根签名参数序号变化只影响 `PropPass.cpp` 内部三处调用；共享的 SRV 表（`t0..t2`）与采样器不变 |
| `src/gameplay/HeroAnim.h/.cpp`（新，登记 `StylizedIsland.vcxproj`） | 纯逻辑状态机（只 include `<cstdint>`/`<cmath>`/`GameContract.h`），见 §8；输出 `struct HeroAnimPose { float4 anim0, anim1; }` + 调试串（clip 名/帧号/混合） | 不碰 GPU；可 `--anim-sim` 离线测 |
| `src/gameplay/GameSession.h/.cpp` | 成员 `HeroAnim m_heroAnim`；`Update()` 末尾喂 `PlayerPose` + `GameMode` + `m_actions.interactPressed`；暴露 `HeroAnimPose HeroAnimFrame() const` 与 `const char* HeroAnimDebug(char*, int) const`；`Init/ResetToSavePoint` 复位；新增 `NotifyInteract(const char* promptKey)` 供 V-11 区分 `BREAK`→Chop 与其余→Interact | 已有 `interactPressed`（当前键 `F`，见 V-04） |
| `src/render/Renderer.cpp` | ① CPU 初始化：`m_props.Load(...)` 之后 `m_props.LoadHero(ResolveAssetRoot() + L"/hero.sihero")` 再 `Place(...)`；② hero 实例 `scale` 1.2 → **1.0**、`outline` 0.5 → **0.6**；③ 每帧 `pfc.heroAnim0 = m_gameSession.HeroAnimFrame().anim0; pfc.heroAnim1 = ...;`（须在 `m_shadowPass.Update(...)` 之前赋值）；④ `m_propPass.RenderShadow` 走 `PropPass` 自己读 `m_props` 的最新 anim 姿态——即 `Props` 存一份"当前帧 heroAnim0/1"（`Renderer` 调 `pfc` 后顺手写回 `m_props.SetHeroAnim(a0,a1)`） | 保留 `--demo-ui` 下 hero 仍由 `PlayerPose` 驱动；`Renderer.cpp:512` 的隐藏逻辑不变 |
| `src/main.cpp` | 新增两个无窗口子命令（与 `--dump-world` 同风格、不建 GPU）：`--hero-check` 读 `assets/hero.sihero` 校验并打印统计；`--anim-sim` 用合成 `PlayerPose` 时间线跑 `HeroAnim` 并打印时间线 | 本环境能跑的逻辑验证入口 |
| `src/ui/Hud` / `UiText.h`（可选） | F1 面板加一行 `角色 动画: Running_A 帧 4.2 混合 0.35`（`UiText::HudHeroFmt`） | 实机确认用；不加也不影响验收（`--anim-sim` 已有） |
| `StylizedIsland.vcxproj` | 登记 `src\gameplay\HeroAnim.h/.cpp` | 惯例；新 hlsl 由构建目录拷贝覆盖 |

**着色器取样伪代码（`Prop.hlsl`）**

```hlsl
// VSInput 额外字段：float instAnim : INSTANIM;  uint vid : SV_VertexID;
const bool animated = (input.instAnim > 0.5f) && (SI_HERO_VERT_COUNT > 0);
HeroPose hp = SampleHeroPose(input.vid, gFrame.heroAnim0, gFrame.heroAnim1, SI_HERO_VERT_COUNT); // animated 时才取样
float3 lp = animated ? hp.pos : input.position;
float3 ln = animated ? hp.nrm : input.normal;
// 后续不变：lp = PropLocalMotion(input, lp * input.instScale); wp = PropRotateY(lp, input.instYaw) + input.instPos;
// VSOutline：float3 base = animated ? hp.pos + hp.snrm * width : input.position + input.normal * width;
```

> 若 `hero.sihero` 加载失败：hero 实例保留旧程序化网格（`anim = 0`），三个 pass 走原静态路径——不会出现"读空缓冲"。

---

## 8. 动画状态机（`HeroAnim`）

**输入**（每帧）：`PlayerPose {x,y,z,yaw,speed,onGround,inWater}`、`GameMode`、`dt`、事件 `interactPressed` / `NotifyInteract(kind)` / `NotifyCleared()`。
**输出**：姿态 A（clip + 帧浮点）、姿态 B、混合权重 `mix`；以及调试信息（状态名、当前 clip、帧号）。

| 状态 | 进入条件（每帧） | 动画 | 播放参数 |
|---|---|---|---|
| Idle | `speed < 0.2` 且无 one-shot 在播 | `Idle` | loop，1.0× |
| Walk | `0.2 ≤ speed < 5.2` | `Walking_A` | loop，`rate = clamp(speed / 4.2, 0.6, 1.5)`（起步慢、拉满略快；实测微调） |
| Run | `speed ≥ 5.2` | `Running_A` | loop，`rate = clamp(speed / 6.4, 0.8, 1.4)` |
| OneShot | 收到触发 | `Interact` / `Chop` / `Cheer` | once；混入 0.08 s、播完混出 0.12 s 回 locomotion；期间 locomotion 仍继续推进时间（方便混出）。`Cheer` 停在末帧等混出 |
| Hidden | `Mode != OnFoot` 或（`Transition` 且目标是 `Sailing`） | — | 沿用 `Renderer` 现有隐藏逻辑（`scale=0`）；回 `OnFoot` 时状态复位为 Idle；`Cheer` 在结算镜头（OnFoot）照常显示 |

- **交叉淡入**：Idle↔Walk↔Run 切换用 0.12 s：A = 旧 clip 当前帧（继续走），B = 新 clip 从 0 帧起，`mix 0→1`，结束后 A 切到新 clip。
- **优先级**：`Cheer > Chop > Interact > locomotion`；新 one-shot 直接以 0.08 s 混入打断旧 one-shot。
- **触发映射**：
  - 交互触发（V-11 落地后由 `InteractableSystem::Trigger` 成功回调）：`promptKey == "BREAK"` → `Chop`；`"LIGHT" / "PUSH" / 上下船` → `Interact`；
  - V-11 未落地前：`GameActions.interactPressed` 直接触发 `Interact`（先让交互键有角色反馈）；
  - `GameFlow == Cleared`（V-15）→ `Cheer`。
- **默认参数**（集中在 `HeroAnim.cpp` 顶部 `constexpr`，便于调）：`kIdleEps = 0.2f`、`kWalkMax = 5.2f`、`kFadeState = 0.12f`、`kFadeIn = 0.08f`、`kFadeOut = 0.12f`；Walk/Run 速率基准 4.2 / 6.4 m/s。
- **可选风格开关**（默认关）：`--anim-hold` 把动画时间量化到 12 fps（"一拍二"抽帧感，对应 ROADMAP_V2 文章里没做的第四环），纯彩蛋、不加工作量。

---

## 9. 验证方案（本环境无法启动 D3D12 GUI → 先离线全过，实机按清单由用户确认）

| # | 手段 | 查什么 | 通过标准 |
|---|---|---|---|
| 1 | `bake_hero.py --sheet` 对照 `preview_knight.png` | 朝向 / 左右手（剑右盾左）/ 比例 / 颜色 / 姿态 / 脚底贴地 | 拼图与预览同款观感：不镜像、不歪、鞋底在 y=0、配色一致 |
| 2 | `build.ps1 -Configuration Release` | C++ 编译链接（HLSL 为运行期编译，构建查不到，靠人工逐行核对） | exit 0、无 error；不新增 warning |
| 3 | `StylizedIsland.exe --hero-check` | sihero 头/长度/bbox/法线抽样 | 打印 `hero.sihero OK: 5227 v, 5432 tri, 88 f, 6 clips, 16.56 MB`；退出码 0 |
| 4 | `StylizedIsland.exe --anim-sim` | 状态机时间线：Idle 1 s → Walk 2 s → Run 1.5 s → Interact → Idle → Cheer | 打印的 clip/帧/混合权重符合 §8；循环段越过末帧回绕；退出码 0 |
| 5 | `--dump-world --island 1 --verify-route` | 离线数据路径未被破坏 | 与改动前一致 PASS |
| 6 | 实机（用户本机，H-08 末尾） | 可见性/站姿/走跑/交互/欢呼/影子/描边/上船隐藏/设备重建/描边开关 | 见下方实机清单 |
| 7 | 性能 | F1 的 GPU ms 与 VRAM | GPU 增量 < 0.1 ms；VRAM 增量 ≤ 20 MB；结果记入 `docs/PERFORMANCE.md` |

**实机清单（6）**：① 进游戏站在出生点能看到原版骑士（修完 §2.2 后才会有）；② 走/跑动作自然、转向正确（面朝移动方向，不是倒退滑行）；③ 按交互键播 `Interact` 并自动回待机；④ 登顶触发 `Cheer`（接 V-15 后）；⑤ 拉近看描边连续、无裂缝，影子轮廓与身体同步；⑥ 上船后角色消失、下船回到 Idle；⑦ `F9` 设备重建后动画仍正常；⑧ `O` 关描边、`T` 关 TAA 下无异常；⑨ 降低分辨率（720p）下描边粗细仍合理。

---

## 10. 任务拆分与排期

**总计 2.5~3 人日**。可以完全独立开工（只动 `Props/PropPass/Renderer/Prop.hlsl/ShadowDepth.hlsl/FrameConstants/SharedTypes`），H-07 需要等 V-11/V-15。

| 编号 | 任务 | 产出 / 涉及文件 | 依赖 | 预估 | 验收 |
|---|---|---|---|---|---|
| **H-01** | 资产入库 | `tools/hero_src/Knight.glb`、`assets/licenses/KayKit_Adventurers_LICENSE.txt`、`docs/ASSETS.md` 加条目（来源/许可/重烘命令） | — | 0.1 d | 文件入库、许可齐 |
| **H-02** | 烘焙脚本与产物 | `tools/bake_hero.py`、`assets/hero.sihero`（≈16.6 MB，入库） | H-01 | 0.5 d | 脚本自检全过；统计与 §4/§5 一致 |
| **H-03** | 离线预览核对 | `--sheet` → `.workbuddy/hero_candidates/bake_sheet.png`；按需修正镜像/绕序/脚底/包围盒 | H-02 | 0.25 d | 与 `preview_knight.png` 同观感（左右手、朝向、配色全对） |
| **H-04** | 加载 + 静态显示 + 修 hero 实例 bug | `RootSignatureBuilder::AddRootSrv`、`Props::LoadHero` / 修 `Place()` / `CreateGpu` 动画缓冲、`PropPass` 主+描边根签名与绑定、`shaders/common/HeroAnim.hlsl`、`Prop.hlsl`（`instAnim` + 三属性取样，先固定 Idle 第 0 帧）、`Renderer` 加载顺序 + scale 1.0 / outline 0.6、`main.cpp --hero-check` | H-03 | 0.5 d | 构建过；`--hero-check` OK；实机出生点能看到静止的原版骑士（`--hero-check` 通过但实机不可见时先查 §2.2） |
| **H-05** | 阴影 pass 同步 | `ShadowDepth.hlsl` 动画分支 + `b1` 根常量、`PropPass::RenderShadow` 根签名/输入布局/绑定、`Props` 存当前 `heroAnim0/1` | H-04 | 0.25 d | 实机：角色影子轮廓与身体姿态一致（走/跑时尤其明显） |
| **H-06** | 状态机 + 帧混合 | `HeroAnim.h/.cpp`（含 `--anim-sim` 入口）、`GameSession` 接线、`FrameConstants.h` + `SharedTypes.h` 加 `heroAnim0/1`（624→656 B）、`HeroAnim.hlsl` 的 A/B 双帧双姿态混合、`Prop.hlsl` VS 接 `gFrame.heroAnim0/1`、vcxproj | H-04 | 0.5 d | `--anim-sim` 符合 §8；实机 Idle/Walk/Run 顺滑、交叉淡入无跳变 |
| **H-07** | 一次性动画与事件 | 交互键 → `Interact`；V-11 `Break` → `Chop`；V-15 `Cleared` → `Cheer`；速率/淡入参数微调 | H-06 + V-11/V-15 | 0.25 d | 点灯/击碎岩石/结算时角色有对应动作，结束后回待机不卡死 |
| **H-08** | 视觉收尾 + 调试行 | 描边宽度与平滑法线裂缝检查、角色脚下接触暗斑（并入 V-31）、F1 角色动画调试行（可选）、`O/T/F9`/720p 回归 | H-05~H-07 | 0.25 d | §9 实机清单全过；性能增量记录 |
| **H-09** | 文档与收口 | `ASSETS.md`、`STATUS.md`、`WORKLOG.md`、`PERFORMANCE.md`、`COLLABORATION.md`（常量偏移 624→656、根签名参数表）、`DEMO_SCRIPT.md` 截图；提交 `feat(hero): ...` | H-08 | 0.25 d | 接手按文档能重烘、能跑、能查 |

**里程碑**：H-04 完 = 能"站着看到新主角"（最大不确定性已过）；H-06 完 = 能走能跑能待机；H-08 完 = 可演示。
**冲突提示**：H-04/H-05 动 `PropPass.cpp`、`Renderer.cpp`，与 `V-08 / V-10 / V-11` 同文件 → 建议 **P0 → P1.5 → P1** 串行，或 P1.5 单独开分支 `feat/hero-kaykit` 最后 rebase。H-02 不动 `bake_props.py`。
**若工期要砍**：最低可交付 = **H-01~H-06（≈2.1 d）**：有动画的走跑待机，交互先只有按键触发 `Interact` 没有 Chop/Cheer 联动；H-08/H-09 收尾 0.5 d 不可省（否则文档/性能缺账）。

---

## 11. 风险与兜底

| 风险 | 影响 | 兜底 |
|---|---|---|
| 镜像方向搞反（背对相机 / 剑盾换手） | 一眼假 | H-03 拼图与预览逐项比对；镜像规则固定为 `x=-x` + 翻转索引绕序；如仍不对，给 bake 加 `--flip x|z` 二分定位 |
| 描边平滑法线仍有裂缝 | 描边断线 | 焊接阈值 1 mm → 2 mm 试；退化时 `--outline-nrm=shading` 改用原始法线；再不行 hero `outline=0`（仅不描边，不影响主/影） |
| 根签名参数序号改动波及别处 | 黑屏 / 调试层报错 | 只改 `PropPass` 自己的两个根签名，参数在 `PropPass.cpp` 内部自洽；构建后开 Debug Layer 跑一次确认无 D3D12 警告 |
| `PerFrameConstants` 624→656 漏改同步点 | 布局错位、花屏 | 两处 `static_assert` + `SharedTypes.h` 同步；`COLLABORATION.md` 更新；与队友改该结构的提交串行 |
| 16.6 MB 资产进 git | clone 稍慢 | 可接受（仓库现有 props 1.4 MB）；若嫌大，改由启动脚本自动重烘（需本机 Python，不推荐默认） |
| 运行期 DXC 编译报错但构建不报 | 实机才发现 | HLSL 改动逐行对照 `RootSignatureBuilder` 参数与 `register`；`--hero-check` 只测 C++ 读文件；最终靠实机 F1/日志确认 |
| 角色与碰撞胶囊不匹配（悬空/陷地） | 穿模 | 烘焙归一化到 `kPlayerHeight = 1.60`、脚底 y=0、面朝 +Z，与现 hero 约定完全一致；`PlayerController` 胶囊 r0.35 不动 |
| 事件时序未定（V-09 事件语义未拆分） | Chop/Interact 触发错 | H-07 排最后，按 V-11 定稿的 `promptKey` 分派；未就绪先只响应交互键 |
| 与 P0/P1 并行改 `Renderer.cpp` | 合并冲突 | 串行或独立分支 rebase |

---

## 12. 默认项（如无另行指示，按此执行）

1. **外观**：原版完整装备（头盔 + 披风 + 右手 `1H_Sword` + 左手 `Spike_Shield`），不改色、不改造型；休闲版仅作 `--variant casual`。
2. **动画集**：6 段（`Idle` / `Walking_A` / `Running_A` / `Interact` / `1H_Melee_Attack_Chop` / `Cheer`），12 fps 烘焙，共 88 帧；不烘焙跳跃/受击/死亡/坐下。
3. **尺寸与描边**：烘焙到 1.60 m、脚底 y=0、面朝 +Z；实例 `scale = 1.0`；`outline = 0.6`。
4. **过渡参数**：状态切换 0.12 s、one-shot 混入 0.08 s / 混出 0.12 s；Walk 基准 4.2 m/s、Run 基准 6.4 m/s。
5. **入库**：`assets/hero.sihero` 随仓库提交（与 `props.siprop` 同策）；源 glb 进 `tools/hero_src/`。
6. **范围**：只替换主角本身；`Place()` 只做 hero 实例保护，不改其他摆放逻辑；不做 GPU 蒙皮。
