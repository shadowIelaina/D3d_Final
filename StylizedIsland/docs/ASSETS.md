# 现成素材调研（资源/场景素材 → StylizedIsland）

调研时间：2026-12-24。目标：看 `资源/场景素材/` 里哪些模型能直接用于 M4 道具，以及怎么接进当前零第三方依赖的 D3D12 工程。

## 结论速览

| 素材包 | 授权 | 格式 | 可用性 | 原因 |
|---|---|---|---|---|
| **SakuraRally_MIT**（`assets/models/props/*.glb`，104 个） | MIT | GLB，**纯色材质**（`baseColorFactor`，0 张贴图）+ 顶点色 AO | ✅ **首选** | 低模、风格统一（赛璐璐日式小岛）、单文件 GLB、无贴图，正好匹配当前 Ramp LUT + Cel 光照管线 |
| **CC0_PolyPizza_Quaternius**（`small_bridge.glb` 等 8 个） | CC0 | GLB | ✅ 可用 | `small_bridge`（2880 tri，木拱桥，单色 Wood 材质）可用；`torii_gate / shrine / lantern / bamboo` 是图集贴图，`mountain*` 只有三色但造型与现有地形重复 |
| CC0_PolyPizza_KayLousberg（shrine / lantern / post_lantern） | CC0 | GLB + 贴图 | ❌ 不用 | 图集贴图，且与 Sakura 的 `stone_lantern / hokora` 重复 |
| CC0_KayKit_*（CityBuilder / Furniture / MedievalHexagon / Restaurant，459 个 gltf） | CC0 | glTF + 单张图集贴图 | ❌ 不用 | 全部依赖一张 atlas 贴图（本工程没有 albedo 贴图管线），且是 chibi 六边形地块比例，与当前岛不搭 |
| CC0_OGA_FabinhoSC_ToonTrees | CC0 | .blend / .fbx + 贴图 | ❌ 不用 | 需要 Blender 转格式、高面数、贴图驱动；现有程序化树已够用 |
| CC0_OGA_doodlebuilt_ToonWaterfall | CC0 | GLB + 贴图 | ❌ 不用 | 17 个 prim、14 个贴图材质的水体特效件，与现有解析海面不匹配 |
| SakuraRally 的 shaders / maps / audio | MIT（音乐另有条款） | Godot | ⚠️ 仅参考 | Godot 着色器不能直接移植，可作美术参考；音频不纳入 |
| 船 / 木船 | — | — | ✅ 已自建 | 全部素材包里都没有 boat / ship / pier / dock 命名模型 → `bake_props.py::build_boat()` 程序化自建红壳白帆龙头小帆船（对标风之杖比例，352 tri） |

**一句话**：SakuraRally 的道具包是现成的最佳素材——低模、纯色、带顶点 AO、和现在的画风完全一致；唯一缺的木船已按「风之杖」风格程序化自建（红船壳 + 金边 + 白帆红徽 + 龙头），随 `props.siprop` 一起烘焙。

## 候选预览

SakuraRally 建筑感道具（鸟居 / 石灯 / 水井 / 长椅 / 小祠 / 地藏 / 神社 / 樱花树 / 松树 / 仓库 / 民居 / 石墙 / 棚）：

![SakuraRally props](assets/preview_sakura_props.png)

SakuraRally 自然与点缀（岩石 / 崖 / 木桩 / 干草卷 / 栅栏 / 旗杆 / 草簇 / 芦苇 / 竹丛 / 花丛）：

![SakuraRally nature](assets/preview_sakura_nature.png)

Quaternius 与 KayLousberg 对比（前两个可用，其余为贴图件）：

![Quaternius & KayLousberg](assets/preview_quaternius_kay.png)

## 接入方式：离线烘焙成 `assets/props.siprop`

运行时**不引入 glTF 解析器**（保持零第三方依赖）：

```
glb ──tools/bake_props.py（纯 Python 标准库）──▶ assets/props.siprop ──▶ 运行时 std::ifstream 读取
```

烘焙时完成的事情：

- 遍历节点层级，把矩阵/TRS 变换烘进顶点（多 prim 合并成一个网格）；
- 材质 `baseColorFactor` → 顶点 `albedo.rgb`；`COLOR_0`（Sakura 的顶点 AO，0.58~1.0）→ 乘进 `albedo`；
- 材质名 → `roughness`（`ROUGHNESS` 表，默认 0.82）、`emissiveFactor` → 自发光强度（石灯纸罩、神社纸窗）；
- `COLOR_TWEAK`（按材质名压饱和）与 `PROP_GAIN`（按道具名整体提亮；`small_bridge` 1.55，Quaternius 木桥基色太暗，实机像黑剪影）；
- 重定位：XZ 包围盒中心归零、底面 y=0，方便按地形高度直接摆；
- 输出 48 B/顶点：`position(12) + normal(12) + color(16: rgb albedo, a = Ramp 行号) + extra(8: roughness, emissive)`。

已烘焙清单（24 个 = 23 个 glb + 1 个程序化船，13,800 三角，27,098 顶点，1,433 KB / `assets/props.siprop` 1.47 MB；标注 ★ 的 13 种在 M4 实际摆放，共 26 实例）：

| 道具 | 三角 | 尺寸(m) | 用途设想 / M4 摆放 |
|---|---:|---|---|
| `torii_large` ★ | 364 | 5.9 × 6.2 × 0.7 | 山顶地标（山脊最平最高草地） |
| `torii_small` | 364 | 2.2 × 2.6 × 0.3 | 步道入口（备选） |
| `shrine` | 1207 | 8.4 × 6.2 × 7.4 | 岛心主建筑（备选） |
| `hokora` ★ | 208 | 0.9 × 1.5 × 0.9 | 水井旁小祠（朝水井） |
| `stone_lantern` ★ | 330 | 1.1 × 2.1 × 1.0 | 石灯笼 ×4（鸟居旁 ×2、水井旁、长椅旁；带自发光纸罩） |
| `jizo` ★ | 298 | 0.5 × 1.1 × 0.5 | 地藏小像 ×2（鸟居旁、长椅旁） |
| `water_well` ★ | 264 | 1.7 × 2.5 × 1.5 | 水井 ×1（中坡平草地，经营点） |
| `bench` ★ | 108 | 1.8 × 0.9 × 0.5 | 长椅 ×2（沙滩上缘草坡，朝下坡） |
| `fence_wood` ★ | 60 | 2.1 × 1.2 × 0.2 | 木栅栏 ×2（水井旁） |
| `stone_wall` ★ | 624 | 2.0 × 0.9 × 0.8 | 石墙段 ×2（鸟居两侧） |
| `flag_pole` | 88 | 2.1 × 5.2 × 0.4 | 旗杆（备选） |
| `log` / `stump` | 124 / 77 | 3.2 / 1.1 | 倒木 ×2（`log`）/ 树桩（备选） |
| `hay_bale_round` | 132 | 1.3 × 1.4 × 1.4 | 干草卷（经营元素，备选） |
| `sakura_a` ★ | 1156 | 6.6 × 5.4 × 5.6 | 樱花树 ×3（中坡，梢部风摆） |
| `pine_a` | 1197 | 5.4 × 7.1 × 5.4 | 松树（备选） |
| `reeds` ★ / `bamboo_clump` ★ / `flowers_patch` | 160 / 1380 / 39 | 0.8 / 5.2 / 0.4 | 岸边芦苇 ×4（沿方位走到水线，风摆）/ 竹丛 ×1（风摆）/ 花丛（备选） |
| `shed` / `kura` / `farmhouse_a` | 492 / 836 / 1060 | 4.5 / 5.1 / 10.4 | 棚屋 / 仓库 / 民居（经营建筑，备选） |
| `small_bridge`（Quaternius）★ | 2880 | 6.9 × 2.3 × 2.6 | 木拱桥 ×1（南岸水线，沿径向） |
| `boat`（程序化自建）★ | 352 | 5.4 × 3.8 × 2.2 | 小帆船 ×1（南岸近岸浅水，升沉/横摇/纵摇） |

烘焙结果往返预览（从 `props.siprop` 重新读出来渲染，确认格式与顶点色正确）：

![baked props](assets/preview_baked_props.png)

## 主角（P1.5）：KayKit Adventurers「Knight」→ `assets/hero.sihero`

| 项 | 值 |
|---|---|
| 来源 | KayKit Adventurers（Kay Lousberg）里的 `Knight.glb`，CC0 |
| 授权 | `assets/licenses/KayKit_Adventurers_LICENSE.txt`（CC0，无需署名，仍记录来源） |
| 源文件 | `tools/hero_src/Knight.glb`（3.49 MiB，41 骨 / 6 蒙皮件 / 4 刚体挂件 / 7 段动画；含内嵌调色板 PNG） |
| 烘焙脚本 | `tools/bake_hero.py`（纯 Python 标准库，含自写的 glb 解析 / 蒙皮 / PNG 编解码） |
| 产物 | `assets/hero.sihero` 15.97 MB：5227 顶点 / 5432 三角 / 88 帧 / 6 段（12 fps 逐帧顶点动画） |
| 预览 | `docs/assets/preview_hero_bake.png`（8 个姿态：正面 / 3-4 / 侧面 / 背面，离线正交投影渲染） |

和道具不同，主角是**动起来**的，所以没有走「运行时骨骼蒙皮」，而是**离线逐帧烘焙顶点动画**：

```
Knight.glb ──bake_hero.py──▶ hero.sihero ──▶ 运行时 StructuredBuffer（根 SRV t3）+ 一次查表
```

- 烘焙时完成：41 骨 LBS 蒙皮（每个动画帧解一次）、`x = -x` 转左手系并翻转绕序（KayKit 是右手系，
  直接塞进本工程会左右手互换 + 面朝 -Z）、调色板贴图**最近邻取色写进顶点色**（本工程没有 albedo 贴图管线，
  4 色以内完全够用）、以 Idle 第 0 帧归一化到 1.60 m 高（= `kPlayerHeight`，脚底 y=0、XZ 居中）、
  每帧算一份**平滑法线**（重合顶点按 1 mm 量化求平均）供 inverted-hull 描边用，避免外扩壳裂缝。
- 运行时只做：`gHeroAnim[kind * (88 * 5227) + frame * 5227 + vid]` 两次查表 + 一次插值（**块主序**：整块位置 →
  整块法线 → 整块平滑法线），**零骨骼、零矩阵数组**。写成「按帧交错」`(frame*3+kind)*N` 会让位置以 3 倍速度前进，
  且 `frame ≥ 30` 之后越界读到法线段（奔跑段模型炸开）——这一条有加载期自检兜底，见 `Props::LoadHero`。
- 保留外观：头盔 + 披风 + 右手剑 + 左手盾（`--variant casual` 可烘休闲版：去头盔/披风/武器）。
- 段表（绝对帧号，`src/gameplay/HeroAnim.h` 与脚本必须一致，`--hero-check` 会核对）：
  `Idle 0-12 / Walking_A 13-25 / Running_A 26-35 / Interact 36-52 / 1H_Melee_Attack_Chop 53-66 / Cheer 67-87`。

复现：

```
python tools/bake_hero.py                     # 只重烘 assets/hero.sihero
python tools/bake_hero.py --sheet             # 顺便重出 docs/assets/preview_hero_bake.png
python tools/bake_hero.py --variant casual    # 休闲版（无头盔/披风/武器）
StylizedIsland.exe --hero-check               # 离线自检：格式 / 长度 / 段表 / 顶点数
StylizedIsland.exe --anim-sim                 # 离线自检：动画状态机时间线断言
```

> 注：结论速览里「CC0_KayKit_* 全部 ❌ 不用」指的是 **CityBuilder / Furniture / MedievalHexagon / Restaurant 四个场景包**
> （chibi 六边形地块比例、图集贴图）；**Adventurers 角色包**只取 Knight 一个模型，图集贴图的问题用
> 「离线取样写进顶点色」绕过了，所以单独列在本节。

## 授权与合规

- **SakuraRally（MIT）**：再分发需保留版权与许可声明。已将 `LICENSE` 与 `README.md` 复制到 `assets/licenses/`（`SakuraRally_LICENSE.txt` / `SakuraRally_README.md`）；`README.md` 的致谢段落需注明来源 `SummerEngine/sakura-rally`。其音乐/环境音不纳入本项目。
- **Quaternius（CC0）**：无需署名，仍在此记录来源（Poly Pizza）。
- **KayKit Adventurers（CC0）**：主角 Knight 模型来自 Kay Lousberg 的 KayKit Adventurers 包，CC0 可商用可改；
  许可文本已复制到 `assets/licenses/KayKit_Adventurers_LICENSE.txt`，工程内只保留该 glb 与烘焙产物。
- 原始素材仍留在 `资源/场景素材/`，工程内只保留烘焙产物与许可文本，不复制原始 glb。

## 复现

```
python tools/bake_props.py            # 按 PROPS 清单重新烘焙 assets/props.siprop
python tools/bake_props.py --list     # 检查清单里的源文件是否存在
python tools/bake_hero.py             # 重烘主角 assets/hero.sihero（源文件 tools/hero_src/Knight.glb）
```

---

## 岛屿与关卡数据怎么改（B-01 ~ B-08 路线 B 交付）

> 本节给后续组员讲清：**要新增/修改一个岛、一条关卡路线、一套交互物，改哪个文件、怎么验证**。
> 所有岛屿数据都是 **IN 文本文件**（`assets/islands/island_NN.ini`），改完不需要重新编译 C++。

### 1. 文件布局

```
assets/islands/
├── island_01.ini          # 首岛（日式神社 shrine）——M7 已上线，坐标实测贴过
├── island_02.ini          # 岛 2（渔村 fishing_village）——B-07 原型，坐标手填待实测
├── island_01_map.bmp     # 512×512 底图（R=陆掩码 / G=等高线 / B=高程 / A=深浅）
├── island_01_landmask.bmp # 256 灰度陆掩码（白=陆黑=海）
└── ...（每个岛一对）
```

### 2. ini 段说明

| 段 | 作用 | 关键字段 |
|---|---|---|
| `[island]` | 岛元数据 | `id` / `name` / `style`（StylePack 名）/ `seed`（地形种子）/ `radius` / `world_size`（须 384，与 Terrain 对齐） |
| `[route]` | 三个关键点 | `dock`（码头）/ `spawn`（出生点，B-05 自动扫）/ `summit`（山顶） |
| `[landmark.NN]` | 海图图钉 | `id` / `kind`（torii/well/dock/bridge/boat/lighthouse/pier/shrine...）/ `pos` / `radius` |
| `[interact.NN]` | B-06 交互物 | `id`（格式 `<岛id>_<kind>_<序号>`）/ `kind`（light/break/push）/ `pos` / `radius` / `requires`（前置交互物 id）/ `savepoint=1`（石灯=存档点） |

**未知键只打 WARN 不崩**——手改时拼错变量名会在日志里看到警告，方便自查。

### 3. 新增一个岛的标准流程（已验证 island_02 走通）

```bash
# 1) 复制 island_01.ini 改 id/name/seed/坐标
copy assets\islands\island_01.ini assets\islands\island_03.ini

# 2) 改完跑离线校验（不建窗口、不建 GPU）
bin\StylizedIsland.exe --dump-world --island 3 --verify-route

# 3) 工具自动：
#    - 加载 ini / 烘焙地形高度场 / 生成 512² 海图 BMP
#    - B-05 扫描 dock 附近干燥沙滩 spawn，打印候选坐标
#    - B-06 模拟交互链（Locked→Available→Done）
#    - B-08 全岛校验（见下表），FAIL 时打具体错误
```

### 4. `--verify-route` 校验项清单（B-08）

| # | 校验项 | 失败示例 |
|---|---|---|
| 1 | id / seed / radius / world_size 非空且正 | `id 不能为 0` |
| 2 | spawn / dock / summit 在岛域内（±192m） | `spawn 超出岛域` |
| 3 | spawn / summit 在岛半径内 | `summit 落在岛半径外` |
| 4 | 地标 pos 在岛域内 | `地标 torii_01 超出岛域` |
| 5 | 地标像素在底图范围内 | `地标 0 像素超出底图范围` |
| 6 | 海图覆盖完全包含岛域 | `海图覆盖范围未完全包含岛域` |
| 7 | 交互物前置 id 存在 | `交互物 1_block_01 的前置 1_rock_01 不存在` |
| 8 | 交互物 ≥3 种（light/break/push 齐全） | `交互物种类 < 3` |
| 9 | 模拟交互产生事件链 | `模拟交互未产生任何事件` |
| 10 | 至少一个 savepoint 石灯 | `缺少 savepoint=1 的石灯` |
| 11 | **主路线 spawn→dock→summit 陆地覆盖率 ≥50%**（每 10m 抽查） | `路线段 dock→summit 陆地覆盖率 23% < 50%（路线断在水里）` |
| 12 | **交互物在陆地上**（height ≥ 0.2m） | `交互物 2_rock_01 泡在水里（height=-0.5）` |
| 13 | **地标半径不重叠** | `地标 pier_01 与 boat_02 距离 0m 过近` |

**任何一条 FAIL 都返回 exitcode=1**，可直接接 CI / 脚本。

### 5. 已发现的常见坑（B-08 实战记录）

1. **改了 `assets/islands/*.ini` 但运行时读的是 `bin/assets/islands/*.ini`**——PostBuildEvent 编译时才 xcopy；手改源 ini 后要么重新编译，要么手动 Copy-Item 到 bin。
2. **dock 和 boat 地标别写同一点**——船在水里、码头在岸上，距离至少差 5~8m，否则地标半径重叠 FAIL。
3. **spawn 不要手写**——B-05 会自动扫 dock 附近干燥沙滩（height ∈ [0.2, 1.5m]），跑一次 `--dump-world` 看日志里的候选坐标抄回 ini 即可。
4. **风格 `style=fishing_village` / `snow_hotspring` 目前是 shrine 副本**——B-04 StylePack 已留接口，但具体配色数值等 CP3 调；渲染时暂时还是按 shrine 出图。

### 6. 工具链一览

| 工具 | 用途 |
|---|---|
| `bin\StylizedIsland.exe --dump-world --island N` | 离线数据自检（不建 GPU） |
| `bin\StylizedIsland.exe --dump-world --island N --verify-route` | 加跑全岛关卡校验 |
| `tools/python/python.exe tools/bmp2png.py <bmp>` | BMP 海图转 PNG 肉眼对比（8-bit 灰度 / 24-bit 真彩都支持） |
| `tools/python/python.exe tools/bake_props.py` | 重烘 props.siprop（**--out 绝不能覆盖已有 siprop，除非素材齐全**） |
| `tools/restore_siprop.py` | 万一 siprop 被覆盖，从 .git 对象库恢复（无命令行 git 时用） |
