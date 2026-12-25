# 演示脚本（DEMO_SCRIPT） —— 路线 C-07

> 用途：① CP4 验收「按 `docs/DEMO_SCRIPT.md` 完整走一遍 10~15 分钟流程」的现场脚本；② 录屏 / 答辩分镜；③ 现在（玩法 A/B 路线尚未落地）就能跑的 **3 分钟 UI 演示**。
> 关联：`docs/WORKSTREAMS.md`（路线 C C-01~C-07）、`docs/STATUS.md`（按键表 / 路线 C 进度）、`docs/PERFORMANCE.md`（性能数据回填）。
> 最后更新：2026-12-25（C-01~C-06 代码完成、C-07 本文档初稿；完整流程待 A/B 路线集成后走通）。

---

## 0. 演示目标（三句话）

1. **看得见的导航**：罗盘带、`[E]` 交互提示、事件横幅、`M` 实时海图（底图 / 等深等高线 / 迷雾 / 图钉）在游玩中一直可用。
2. **走得通的路线**：默认启动 → 步行看岛 → 上船出航 → 靠岸下船 → 登山解谜 → 登顶反馈 → 开海图标记 → 换岛，10~15 分钟不用重启。
3. **可复现的数据**：全程 1080p / Release，演示结束记录 TRI、DC、GPU、CPU、FPS、VRAM，回填 `docs/PERFORMANCE.md`。

---

## 1. 准备（5 分钟）

| 项 | 做法 |
|---|---|
| 构建 | `powershell -ExecutionPolicy Bypass -File .\build.ps1 -Configuration Release`（或根目录 `一键启动StylizedIsland.bat`），确认 `exit 0` |
| 启动（完整体验） | `bin\StylizedIsland.exe`（默认关闭导航叠层 = M7 基线画面；A/B 路线集成后 `GameSession` 会自动填 `NavState` / 世界事件） |
| 启动（**当前可跑**） | **双击根目录 `一键启动StylizedIsland.bat`**（默认带 `--demo-ui`，编译 Release 并启动），或 `bin\StylizedIsland.exe --demo-ui`（假位姿 / 假事件驱动路线 C 全部界面）；要回 M7 基线用 `一键启动StylizedIsland.bat /plain` |
| 录制 | 1080p 窗口或全屏，OBS 60 fps；关掉其它全屏应用；事先按一次 `F1` 确认调试面板可见（演示性能数据时用） |
| 音量 | 系统音量 50%；若日志出现 `音频占位：…` 可确认后端（`xaudio2` / `winmm` / 静默） |
| 日志 | 运行目录下 `island.log`：`--demo-ui 已启用`、`导航叠层：--demo-ui 假数据源就绪`、`音频占位：…` |

> **现在能跑的 3 分钟版**（A/B 未合入前）：双击 `一键启动StylizedIsland.bat`（默认 `--demo-ui`），按下表 §3 的「UI 段」走 3 分钟即可覆盖路线 C 全部交付物；§2 的 10~15 分钟完整流程在 A/B 路线合入后的 CP4 走。

---

## 2. 完整流程（10~15 分钟，CP4 验收）

| 时间 | 环节 | 操作（键位见 `STATUS.md`） | 画面 / UI 反馈（验收点） |
|---|---|---|---|
| 0:00–0:45 | 启动与基线 | 双击启动；等画面与罗盘带出现（调试面板默认收起）；按 `F1` 展开调试面板 | 首岛日出视角稳定无抖（TAA 静止冻结）；HUD 显示 `TRI / DC / GPU … VRAM …`；罗盘带无或按 `NavState.showCompass` 出现；**无报错弹窗**；`island.log` 尾部正常 |
| 0:45–2:00 | 环绕看岛 | `RMB` 拖动环视 / `滚轮` 推拉 / `WASD` 平移 | 罗盘带随视角平滑转动（约 70 ms 收敛，不跳变）；`HDG xxx 方位` 与视线一致；目标菱形在带上沿滑动；`OBJ xxM` 随距离刷新 |
| 2:00–3:30 | 步行看岛 | `WASD` 行走（`Shift` 跑）；靠近地标 | 走到可交互物附近出现屏中下 `[E] LIGHT / PUSH / BREAK`（淡入）；离开淡出；靠近岸边/船出现 `[E] BOARD` |
| 3:30–5:30 | 出航 | `E` 上船；`W/S` 推进/倒车，`A/D` 转舵 | 上船播 `BOARD` 占位音；罗盘读数切到船头朝向；屏中下提示变 `[E] LAND`（靠近可下船岸）；小船随浪起伏；船尾泡沫环 |
| 5:30–7:00 | 靠岸下船 | 驶向沙滩浅滩；`E` 下船 | 下船播 `LAND` 音；提示消失；镜头回到步行跟拍；罗盘读数切回相机朝向 |
| 7:00–9:30 | 登山解谜 | 沿山路/石阶/木桥上坡；`E` 点燃石灯、击碎岩石、推动石块；走到存档点 | 每次交互弹事件横幅：`LANTERN LIT`（金）/`ROCK BROKEN`/`BLOCK PUSHED`（乳白），2.6 s 后淡出；`SAVED`（浅青）；提示与横幅不重叠；同事件不刷屏（3 s 去重） |
| 9:30–10:30 | 登顶反馈 | 站上山顶触发点 | 横幅 `SUMMIT REACHED`（金）；播放 `Summit` 占位音；海图对应地标由 `?` 变金色菱形 + 标签 `SUMMIT` |
| 10:30–12:30 | 开海图 + 图钉 | `M` 开图；`滚轮` 放大到 2~3×；`左键` 在岸边点 3 个图钉；拖动平移；`右键` 删掉 1 个 | 开图瞬间压暗 + 面板；播放 `UiOpen`；`SEA CHART / <岛名>` 页头；底图与迷雾正常显示（已探索区亮、未探索区深色雾）；玩家箭头位置=当前位姿、朝向正确；缩放 0.5~3×、平移不出图；`PINS 3 / 8` → 删后 `2 / 8`；侧栏 `ZOOM / SPAN / OBJECTIVE / YOUR POSITION` 数值随缩放与位姿变化；`Esc` 关图（先关图不退出，播 `UiClose`） |
| 12:30–14:00 | 换岛 | 驾船出海去下一座岛（迷雾随行进揭示） | 靠近/登上新岛：横幅 `NEW ISLAND - <NAME>`（青）；播放 `DiscoverIsland`；海图切岛（底图/地标/迷雾换成新岛，图钉与缩放重置为 1×/居中）；`ISLAND #n` 更新 |
| 14:00–15:00 | 收尾 | 关图；按 `F1` 展开调试面板看 TRI/DC/GPU/VRAM 读两遍（静止 3 s 后），再按 `F1` 收起回正常画面；`F9` 演练一次 | 数值记录到 §4 表；`F9` 重建后画面/海图/迷雾/图钉不丢（图钉在 CPU 侧 `NavState`）；`Esc`（图已关）才退出；`island.log` 正常关闭 |

**判定（P0/P1 零容忍）**：① 任意界面元素越界/互相压字；② 开图时相机仍被鼠标拖动；③ 右键删钉坐标错误；④ `F9` 后海图花屏或迷雾回退到初始；⑤ 无声卡环境崩溃或卡顿。

---

## 3. `--demo-ui` 三分钟版（现在就能跑，覆盖路线 C 全部交付物）

启动：双击根目录 `一键启动StylizedIsland.bat`（默认带 `--demo-ui`；等价于 `bin\StylizedIsland.exe --demo-ui`）。演示假数据每 48 s 一轮：玩家沿半径 68 m 的圆环绕岛行走并揭示迷雾（半径 104 m），6 个地标（`DOCK` 初始已发现）、假船在码头旁、目标在岛心北 26 m。

| 时间 | 看什么 | 验收点 |
|---|---|---|
| 0:00–0:10 | 启动后 HUD 多一行 `NAV : DEMO-UI (M MAP / ESC CLOSE)`；调试面板下方出现罗盘带 | 罗盘带在调试面板**下方**（不相压）；带下 `HDG xxx 方位` 随玩家绕行连续变化；目标菱形 + `OBJ xxM` 跟着走 |
| 0:02 | 横幅 `NEW ISLAND - SHRINE ISLE`（青，滑入 0.22 s / 2.6 s 后淡出） | 横幅在罗盘两行读数之下，不压 `[E]` 提示；同屏只有一条 |
| 0:05–0:10 | `[E] BOARD`（5~9.5 s）→ 消失；`0:13–0:17` `[E] LIGHT`；`0:22–0:25.5` `[E] BREAK`；`0:34–0:37.5` `[E] PUSH`；`0:42–0:46` `[E] LAND` | 提示淡入淡出、无闪烁；`[E] ` 金色、键名白色 |
| 0:09 / 0:14.5 / 0:20 / 0:26 / 0:31 / 0:38 | 横幅依次 `COLLECTED 1 / 8`（薄荷）、`SAVED`（浅青）、`LANTERN LIT`（乳白）、`COLLECTED 2 / 8`、`OBJECTIVE UPDATED`、`SUMMIT REACHED`（金） | 队列不堆积（尾部 >4 s 丢弃）；重复文案不连刷；`SUMMIT REACHED` 出现时海图 `SUMMIT` 地标已变金菱 |
| 任意时刻按 `M` | 海图打开、演示时钟冻结（玩家/事件停住）、相机不再响应鼠标；播 `UiOpen` | 面板 80/54 边距 + 金边；页头 `SEA CHART / SHRINE ISLE` + 右上 `M / ESC CLOSE`；页脚 `NORTH UP - CONTOURS = ELEVATION / DEPTH LINES = SEA`；视口内：已探明岛面（米黄→草绿 + 等高线）、岸线等深线、未探明深色雾；已发现地标金菱 + 标签、未发现灰菱 + `?`；木色 `BOAT`；红菱 `OBJECTIVE`；蓝白箭头 `YOU ARE HERE` 指向 yaw；右上指北框；左下 `100 M` 比例尺；侧栏 `SHRINE ISLE / ISLAND #1 ON FOOT / ZOOM 1.00X SPAN 504 M / OBJECTIVE(DISTANCE·BEARING·TARGET ISLAND) / YOUR POSITION / LEGEND(7 项) / PINS 0 / 8 / 两行操作提示` |
| 图内操作 | 滚轮放大到 3×（`ZOOM` 读数变化、`SPAN` 不变、可拖动平移且不出图）→ 左键点 3 个图钉（粉/青交替、`PINS 3 / 8`）→ 按住左键拖 30 px（平移、不误放钉）→ 右键点最近图钉（少一个）→ 方向键平移 → 把缩放滚回 0.5× | 图钉不越出视口被裁掉；右键删的是光标附近那颗（不是屏幕中心那颗）；`0.5×` 时不能平移（居中）；同位置放满 8 个后再点无效 |
| `Esc` 或 `M` | 关图，播 `UiClose`，演示时钟恢复走、相机恢复 | 关图后再按 `Esc` 才退出；`M` 反复开关不残留状态 |
| `F1` | 展开 / 收起左上角调试面板（默认收起）；叠层始终显示，面板展开时罗盘/横幅自动让到面板下方，收起后罗盘回到顶部居中 | 展开时面板不遮挡罗盘（罗盘下移让位）；收起后罗盘贴顶居中（top = 20·s）；罗盘/横幅/海图状态延续（演示时钟未乱跳） |
| `F9`（可选） | 设备重建演练 | 重建后海图底图与迷雾仍在（`CreateGpu` 已重置加载标记强制重传），演示数据与时钟保留，不崩溃 |

**截图归档**（放入 `docs/screenshots/`，命名沿用 `C_demo_*.png`）：

| 文件 | 内容 |
|---|---|
| `C_demo_compass_banner.png` | 游玩态 1080p：罗盘带 + HDG/OBJ + 横幅（建议截 `NEW ISLAND` 或 `SUMMIT REACHED`） |
| `C_demo_prompt.png` | `[E] LIGHT` 或 `[E] BOARD` 提示 |
| `C_demo_chart.png` | 海图打开、1×、已探明岛面 + 侧栏 |
| `C_demo_chart_pins_zoom.png` | 海图放大 2~3× + 3 个图钉 + 平移后 |
| `C_demo_summit.png` | 登顶横幅 + 海图 `SUMMIT` 地标已点亮（可两张拼或先后截） |
| `C_demo_720p.png` | 1280×720 任一界面（验证 0.667 缩放不越界） |

---

## 4. 性能与验收记录（演示完回填）

| 场景 | TRI | DC | GPU ms | CPU ms | FPS | VRAM MB | 备注 |
|---|---|---|---|---|---|---|---|
| 默认启动 · 静止（基线，M7） | | | | | | | 已有：311,589 / 98 / 2.60 / 6.78 / 142.1 / 待填 |
| `--demo-ui` · 游玩态（面板 + 罗盘 + 横幅 + 提示） | | | | | | | 叠层应 ≈ +2~3 DC / 数百 TRI（HUD 行已计入） |
| `--demo-ui` · 海图 1× | | | | | | | +4 DC（蒙版 / 海图 / 迷雾 / 前景） |
| `--demo-ui` · 海图 3× + 3 图钉 | | | | | | | 与 1× 同批次数，三角形多一些 |
| `--demo-ui` · `F9` 重建后首秒 | | | | | | | 观察迷雾重传一次（`Uploader` 阻塞）的卡顿是否可感 |

**路线 C 待实测项（回填 `docs/PERFORMANCE.md` 与 `STATUS.md`）**：叠层帧时增量（HUD/叠层合计仍应 < 0.05 ms）、VRAM 增量（底图 1 MiB + 迷雾 64 KiB + 顶点缓冲，预期 < 2 MiB）、`F9` 后首帧重传耗时。

---

## 5. 异常处理

| 现象 | 排查 |
|---|---|
| 按 `M` 没反应 | 是否 `--demo-ui` 启动；日志有 `--demo-ui 已启用` / `假数据源就绪` 吗；`NavState.mapOpen` 是否被 A 每帧重置为 false（接线时 A 不要覆盖 C 回写的 `mapOpen / mapZoom / mapPanX / mapPanY`） |
| 海图全黑 | 没收到底图/迷雾：`NavState.map` 为空会画 `CHART DATA LOADING ...`；若画了底图但全黑 → 迷雾未揭示（`fog` 全 0） |
| 右键把鼠标锁住/删钉位置错 | `main.cpp` 每帧 `window.SetCaptureEnabled(!renderer.WantsFreeCursor())` 是否被改掉 |
| 没声音 | 日志 `音频占位：…`：`xaudio2` 正常；`退回 winmm` 为回退；`XAudio2Create 失败 / CreateMasteringVoice 失败` 即静默降级（无声卡环境属预期） |
| 叠层压住调试面板 | `SetTopInsetPx(panelBottom + 8)` 是否仍按 `Hud::Build` 同一公式算面板高度（改 HUD 行数/字号时同步） |
