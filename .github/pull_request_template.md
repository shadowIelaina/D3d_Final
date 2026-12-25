## 关联

- Issue：Closes #
- 路线：A / B / C
- 目标 CP：CP0 / CP1 / CP2 / CP3 / CP4

## 改了什么

<!-- 一两句话说明改动与原因；跨路线影响写清楚 -->

## 验收证据（必填）

- [ ] 本地 `build.ps1 -Configuration Release` exit 0，无新增 warning（贴关键日志行）
- [ ] 实机 1080p 截图（归档路径 `docs/screenshots/...`）或离线预览
- [ ] 改动了 `.hlsl`：已过 DXC（`ps_6_5/6_0`、`vs_6_5/6_0`）并同步 `bin/shaders`
- [ ] 新增/改动 GPU 资源：`F9` 重建通过，VRAM 不逐次上涨
- [ ] HUD 性能：GPU ___ ms / VRAM ___ MB（相对 main 变化 ___）
- [ ] 未引入第三方依赖（新增系统库：无 / `xinput.lib` / `xaudio2.lib` / `winmm.lib`）
- [ ] `docs/WORKLOG.md` 已追加（`[A]` / `[B]` / `[C]` 前缀）

## 共享文件 / 接口契约

<!-- 触碰了哪些共享文件（见 WORKSTREAMS.md §4.2）；是否改 GameContract.h / PerFrameConstants / 根签名；无则写“无” -->
- 共享文件：
- 契约变更：无 / 见下方 Contract change

<!-- 如有契约变更（需三方 LGTM）：
### Contract change
- 字段/签名：
- 原因：
- 影响方：
- 兼容期：
-->

## 回滚

<!-- 本 PR 如何独立 revert；是否依赖其他未合入分支 -->
- 可独立 revert：是 / 否（依赖：）
