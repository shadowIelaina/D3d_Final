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

## 授权与合规

- **SakuraRally（MIT）**：再分发需保留版权与许可声明。已将 `LICENSE` 与 `README.md` 复制到 `assets/licenses/`（`SakuraRally_LICENSE.txt` / `SakuraRally_README.md`）；`README.md` 的致谢段落需注明来源 `SummerEngine/sakura-rally`。其音乐/环境音不纳入本项目。
- **Quaternius（CC0）**：无需署名，仍在此记录来源（Poly Pizza）。
- 原始素材仍留在 `资源/场景素材/`，工程内只保留烘焙产物与许可文本，不复制原始 glb。

## 复现

```
python tools/bake_props.py            # 按 PROPS 清单重新烘焙 assets/props.siprop
python tools/bake_props.py --list     # 检查清单里的源文件是否存在
```
