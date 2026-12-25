#!/usr/bin/env python3
# 合并 STATUS.md：main 版为底稿 + 插入路线 B 内容（网页解冲突用）
import io

with open(r"C:\Users\lwf\Desktop\D3d_Final\StylizedIsland\tools\main_STATUS.md", encoding="utf-8") as f:
    lines = f.readlines()

# ── 1. 替换第 6 行（最后更新）──
lines[5] = ("最后更新：2026-12-25 12:05（**路线 C（导航与界面）C-01~C-07 全部完成**：10:16 实机确认 `--demo-ui` 罗盘/面板/`M` 键海图，"
            "10:32 屏外目标边缘箭头，10:45 界面全中文化 + 中文点阵，10:50 海图收集/地标进度，11:18/11:41 实机截图确认中文游玩态与 2.66× 海图，"
            "11:22 修复罗盘负航向错档；**路线 B（玩法数据层）B-01~B-08 全部完成**：岛 ini 底座、MapBaker 海图、hero/boat 接口、StylePack、"
            "QuerySurface + 沙滩 spawn、交互物系统、多岛管线 island_02、13 项 `--verify-route` 校验工具；M7 性能收口待实机演练；**路线 A（角色/相机/驾船/多岛渲染）未开工**）\n")

# ── 2. 在「一句话现状」第 12 行后插入路线 B 段落 ──
b_intro = (
    "\n"
    "**玩法线三条并行路线进度**：路线 C（导航界面）与路线 B（玩法数据层）已完成，路线 A（操控/相机/驾船/多岛渲染接线）未开工。\n"
    "路线 B 交付物：岛 ini 数据底座（`assets/islands/island_NN.ini`）、MapBaker 海图（512² 底图 + 256² 迷雾）、hero/boat 拆分接口、"
    "StylePack 风格包（RampBaker 参数化，shrine 逐字节对齐）、QuerySurface 表面查询 + 干燥沙滩 spawn 标定、"
    "交互物系统（Light/Break/Push + 事件队列）、多岛管线原型（island_02 渔村岛）、全岛关卡校验工具（13 项 `--verify-route`）。"
    "离线验证通道：`StylizedIsland.exe --dump-world --island N --verify-route`（不建 GPU）。\n"
)
lines.insert(12, b_intro)

# ── 3. 在「三·二、路线 C」表之后（第 95 行 viewYaw 提醒后）插入「三·三、路线 B」表 ──
b_table_start = None
for i, ln in enumerate(lines):
    if ln.startswith("## 四、未完成"):
        b_table_start = i
        break

b_table = (
    "\n## 三·三、路线 B（玩法数据层）进度 —— `docs/WORKSTREAMS.md` B-01~B-08（2026-12-25 完成）\n\n"
    "**纯 CPU 数据层、不建 GPU**；离线 `--dump-world --island N --verify-route` 验证（两岛全 PASS）。\n\n"
    "| Issue | 内容 | 状态 |\n"
    "|---|---|---|\n"
    "| B-01 | 世界数据底座（IniDoc / IslandDesc / WorldRuntime）+ `island_01.ini`（首岛硬编码 1:1 导出） | ✅ |\n"
    "| B-02 | MapBaker 海图（512² RGBA 底图 + 256² 迷雾 + 地标图钉，R=陆掩码/G=等高线/B=高程/A=深浅） | ✅ |\n"
    "| B-03 | hero/boat 拆分：`Props::Place(excludeBoat)` + `BoatMeshIndex/HeroMeshIndex()`；`bake_props.py` 新增 `build_hero()` 低模 Q 版角色（210 三角） | ✅ 接口（资产待重烘） |\n"
    "| B-04 | StylePack 风格包（CelRamp/SkyPack/WaterPack/VegetationPack）+ `RampBaker::SetStyle()` 参数化，shrine 预设逐字节对齐现版 | ✅ |\n"
    "| B-05 | `QuerySurface(x,z)` 表面查询（高度/水深/坡度/walkable/landing）+ 干燥沙滩 spawn 自动标定（首岛 (60.6,133.5)、岛 2 (-119.3,94.5)） | ✅ |\n"
    "| B-06 | 交互物系统（Light/Break/Push + 状态机 Locked→Available→Done + WorldEvent 队列 + 登顶判定 + 存档点） | ✅ |\n"
    "| B-07 | 多岛管线：`--island N` 开关、地形 seed 从 ini 读、`island_02.ini` 渔村岛原型（换 ini→换 seed→换地形，轮廓实测不同） | ✅ 原型 |\n"
    "| B-08 | 全岛关卡校验工具（13 项 `--verify-route`：路线连通/交互物在陆地/地标不重叠）+ `docs/ASSETS.md` 岛屿数据改法文档 | ✅ |\n\n"
    "> **给路线 A**：B 的全部接口在 `src/world/WorldRuntime.h` 与 `src/gameplay/GameContract.h`（main 版已冻结）；"
    "`InteractableSystem::NearestAvailable()` 返回最近交互物、`DrainEvents()` 取走事件队列、`CheckSummit()` 登顶判定、`LastSavePoint()` 存档点回退。\n"
    "> **给路线 C**：`WorldRuntime::Map()` 直接返回 `IslandMapData`（底图 RGBA + 迷雾 + 32 图钉），与 C-04/C-05 已画好的海图叠层对接即可。\n"
)

# 在「## 四、未完成」之前插入路线 B 表
if b_table_start is not None:
    lines.insert(b_table_start, b_table)

# ── 4. 替换「## 四、未完成」玩法线表（main 版是 ⬜ 规划，改成按 A/B/C 标注）──
# 找到表格开始（| ~~M6~~ |）和结束（| M13 行）
m6_idx = None; m13_idx = None
for i, ln in enumerate(lines):
    if ln.startswith("| ~~M6~~"):
        m6_idx = i
    if ln.startswith("| M13"):
        m13_idx = i
        break

if m6_idx is not None and m13_idx is not None:
    new_rows = [
        "| ~~M6~~ | ~~HUD 调参面板（太阳/时段/色板/Cel 阶数/雾/风/种子/后处理/水）~~ | ❌ 已取消并回退（09:18）：场景固定，不做运行时环境调参；动态天气后续再议 |\n",
        "| M8 | 玩法骨架：角色胶囊体 + 风之杖 HD 式第三人称跟拍相机（环绕/推拉/回正/浪涌浮动）+ 输入层 + 地形行走碰撞 | ⬜ 路线 A |\n",
        "| M9 | 航海：小船从静态道具变可驾驶实体（推进/舵/惯性/随浪姿态）、浅滩搁浅、靠岸上下船、航迹泡沫 | ⬜ 路线 A |\n",
        "| M10 | 首座日式岛「海→山」通关关卡：山路/台阶/栈道/木桥连通、可交互障碍与解锁、登顶反馈 | ⬜ 路线 A+B（数据 B 已备） |\n",
        "| M11 | 多岛与风格包：世界描述→多座岛程序化生成；≥3 种地域风格；远景 LOD | ⬜ 路线 A+B（岛 2 原型已通） |\n",
        "| M12 | 地图与导航：罗盘 HUD、`M` 实时海图 | ✅ 路线 C（C-01~C-07 完成） |\n",
        "| M13 | 内容与收口：难度曲线、收集物、音效/配乐占位、多岛性能复测、操作说明与演示脚本 | ⬜ 路线 A/C |\n",
    ]
    lines = lines[:m6_idx] + new_rows + lines[m13_idx+1:]

out = "".join(lines)
with open(r"C:\Users\lwf\Desktop\D3d_Final\StylizedIsland\tools\merged_STATUS.md", "w", encoding="utf-8") as f:
    f.write(out)
print(f"合并完成: {len(out)} 字节, {len(lines)} 行 -> tools/merged_STATUS.md")
