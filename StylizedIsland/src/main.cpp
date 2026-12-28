// ─────────────────────────────────────────────────────────────
// StylizedIsland（风之屿）— 入口
// 原生 Win32 + D3D12，零第三方依赖；M0 里程碑：窗口 / 交换链 / 清屏 / HUD。
// ─────────────────────────────────────────────────────────────

#include <windows.h>

#include <cmath>
#include <cwchar>
#include <string>

#include "core/Log.h"
#include "core/Timer.h"
#include "core/Window.h"
#include "gameplay/GameFlow.h"
#include "render/Renderer.h"
#include "scene/Terrain.h"
#include "world/WorldRuntime.h"

namespace {

// 启动参数里的 --island N（缺省 1）：--dump-world / --flow-sim 的离线分支共用
uint32_t ParseIslandArg() {
    uint32_t islandId = 1;
    const wchar_t* p = std::wcsstr(GetCommandLineW(), L"--island");
    if (p != nullptr) {
        islandId = static_cast<uint32_t>(std::wcstoul(p + 8, nullptr, 10));
        if (islandId == 0) islandId = 1;
    }
    return islandId;
}

// 解析 M8+ 启动开关（A-01）：--demo-nav / --demo-ui / --island=N / --style=N / --start=boat
// 未带这些参数时全部走默认值，画面与 M7 一致。
si::GameLaunchConfig ParseLaunchConfig() {
    si::GameLaunchConfig cfg;
    const std::wstring cmd = GetCommandLineW();
    auto has = [&](const wchar_t* flag) { return cmd.find(flag) != std::wstring::npos; };

    if (has(L"--demo-nav")) cfg.demoNav = true;
    if (has(L"--demo-ui")) cfg.demoUi = true;
    if (has(L"--start=boat")) cfg.startOnBoat = true;

    // --island=N / --style=N：取 N（简单宽字符解析，不引命令行库）
    auto parseIntAfter = [&](const wchar_t* flag) -> int {
        const size_t pos = cmd.find(flag);
        if (pos == std::wstring::npos) return -1;
        const wchar_t* p = cmd.c_str() + pos + wcslen(flag);
        int v = 0;
        while (*p >= L'0' && *p <= L'9') { v = v * 10 + (*p - L'0'); ++p; }
        return v;
    };
    const int island = parseIntAfter(L"--island=");
    if (island >= 1) cfg.island = island;
    const int style = parseIntAfter(L"--style=");
    if (style >= 0) cfg.style = style;

    // V-27：离线性能回归 / 截帧（默认全关）
    if (has(L"--bench")) cfg.bench = true;
    if (has(L"--bench-sweep")) cfg.benchSweep = true;
    const int benchView = parseIntAfter(L"--bench-view=");
    if (benchView >= 0) cfg.benchView = benchView;
    const int benchFrames = parseIntAfter(L"--bench-frames=");
    if (benchFrames > 0) cfg.benchFrames = benchFrames;
    const int benchWarmup = parseIntAfter(L"--bench-warmup=");
    if (benchWarmup >= 0) cfg.benchWarmup = benchWarmup;
    const int benchVsync = parseIntAfter(L"--bench-vsync=");
    if (benchVsync >= 0) cfg.benchVsync = benchVsync;
    return cfg;
}

// QPC 计时器：只用于测量 CPU 帧提交耗时
struct Stopwatch {
    LARGE_INTEGER freq{};
    Stopwatch() { QueryPerformanceFrequency(&freq); }
    double NowMs() const {
        LARGE_INTEGER c;
        QueryPerformanceCounter(&c);
        return static_cast<double>(c.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
    }
};

// UTF-8 → UTF-16，保证中文错误信息正常显示（MessageBoxW）
std::wstring Utf8ToWide(const char* text) {
    if (!text) return L"";
    const int len = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), len);
    return out;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    // 系统 DPI 感知：客户区按物理像素创建，保证 1080p 内容不被拉伸
    SetProcessDPIAware();
    si::LogInit();
    si::LogInfo("=== StylizedIsland 启动（M5）===");

    // CP0（路线 B / B-01/B-02）：--dump-world 只做世界数据与海图自检，不建窗口、不建 GPU
    if (std::wcsstr(GetCommandLineW(), L"--dump-world") != nullptr) {
        // B-07：解析 --island N（默认 1），多岛原型验证
        const uint32_t islandId = ParseIslandArg();

        si::WorldRuntime world;
        // 先加载岛 ini 拿 seed，再用该 seed 建 CPU 地形（多岛不同 seed → 不同地形）
        const bool loadedIni = world.LoadIsland(islandId);
        const uint32_t seed = loadedIni ? world.Desc().seed : 20261224u;
        si::Terrain terrain;
        terrain.Generate(seed);
        const bool ok = loadedIni && world.BuildIslandCpu(&terrain);
        bool routeOk = true;
        if (ok) {
            world.DumpWorld();

            // B-05 自检：用 FindWalkableSpawn 扫描 dock 附近的干燥沙滩 spawn 候选
            float sx = 0.0f, sz = 0.0f;
            if (world.FindWalkableSpawn(sx, sz)) {
                const si::SurfaceInfo s = world.QuerySurface(sx, sz);
                si::LogInfo("B-05 沙滩 spawn 候选: (%.1f, %.1f)  height=%.2f  depth=%.2f（对照 ini spawn (%.1f, %.1f)）",
                            sx, sz, s.height, s.depth, world.Desc().spawn.x, world.Desc().spawn.z);
                // 校验 ini spawn 是否已被沙滩候选更新（P2 V-19 起 spawn 允许为了取景后撤，仅提示差值）
                const auto& d = world.Desc();
                const float spawnGap = std::hypot(d.spawn.x - sx, d.spawn.z - sz);
                si::LogInfo("B-05 ini spawn (%.1f, %.1f) 与沙滩候选相差 %.1f m（ini 为准；取景需要时可后撤出生点）",
                            d.spawn.x, d.spawn.z, spawnGap);
            } else {
                si::LogWarn("B-05 未找到 dock 附近的干燥沙滩 spawn");
            }

            // B-06：--verify-route 关卡校验（若命令行带此开关）
            if (std::wcsstr(GetCommandLineW(), L"--verify-route") != nullptr) {
                routeOk = world.VerifyRoute();
            }

            // B-02 离线验收：把底图导出为 BMP（按岛 id 命名）
            wchar_t baseName[32];
            swprintf(baseName, 32, L"island_%02u", islandId);
            const std::wstring dir = si::WorldRuntime::IslandPath(islandId).substr(0, si::WorldRuntime::IslandPath(islandId).find_last_of(L"\\/") + 1);
            world.Baker().SavePreviewBmp(dir + baseName + std::wstring(L"_map.bmp"));
            world.Baker().SaveLandMaskBmp(dir + baseName + std::wstring(L"_landmask.bmp"));   // 灰度陆掩码（白=陆）
        }
        const int code = (ok && routeOk) ? 0 : 1;
        si::LogInfo("--dump-world 结束，code=%d", code);
        si::LogShutdown();
        return code;
    }

    // P2 V-12：--flow-sim 只跑 GameFlow 七阶段离线全链（无窗口、无 GPU；与 --dump-world 同一条数据加载路径）
    if (std::wcsstr(GetCommandLineW(), L"--flow-sim") != nullptr) {
        const uint32_t islandId = ParseIslandArg();
        si::WorldRuntime world;
        const bool loadedIni = world.LoadIsland(islandId);
        const uint32_t seed = loadedIni ? world.Desc().seed : 20261224u;
        si::Terrain terrain;
        terrain.Generate(seed);
        const bool ok = loadedIni && world.BuildIslandCpu(&terrain);
        if (!ok) {
            si::LogError("--flow-sim 失败：岛 %u 加载/建岛失败", islandId);
            si::LogShutdown();
            return 1;
        }
        const bool flowOk = si::RunFlowSim(world);
        const int code = flowOk ? 0 : 1;
        si::LogInfo("--flow-sim 结束（岛 %u），code=%d", islandId, code);
        si::LogShutdown();
        return code;
    }

    int exitCode = 0;
    try {
        si::Window window;
        if (!window.Create(instance, L"StylizedIsland - Wind Isle (M5)", 1920, 1080)) {
            throw std::runtime_error("窗口创建失败");
        }

        si::Renderer renderer;
        // 路线 C：--demo-ui 假数据模式（罗盘 / 提示 / 事件横幅 / M 键海图；默认关闭、画面与 M7 一致）
        const bool demoUi = std::wcsstr(GetCommandLineW(), L"--demo-ui") != nullptr;
        renderer.SetDemoUi(demoUi);
        // A-01：注入 M8+ 启动开关（默认值下画面与 M7 一致）
        renderer.SetLaunchConfig(ParseLaunchConfig());
        renderer.Init(window.Handle(), window.ClientWidth(), window.ClientHeight());
        if (demoUi) si::LogInfo("路线 C：--demo-ui 已启用（假位姿 / 假事件驱动导航叠层；M 开关海图，Esc 关图）");

        si::Timer timer;
        timer.Start();

        si::Input& input = window.GetInput();
        Stopwatch stopwatch;
        double lastCpuMs = 0.0;

        // M7 设备丢失恢复演练：F9 随时手动重建一次 GPU 资源；命令行带 --test-device-lost 时
        // 启动后自动重建 3 次（每 90 帧一次），用于验证重建路径不崩溃、不泄漏、画面不残留。
        const bool autoDrill = std::wcsstr(GetCommandLineW(), L"--test-device-lost") != nullptr;
        uint64_t drillTicks = 0;
        int drillRemaining = autoDrill ? 3 : 0;
        if (autoDrill) si::LogInfo("M7 演练：--test-device-lost 已启用，将自动重建 GPU 资源 3 次");

        // 输入边沿（pressed / released / wheel）必须在消息派发【之前】清空：
        // PumpMessages 里的 WM_KEYDOWN 会写入 m_pressed，若之后才 NewFrame 会把本帧按键清掉
        // （症状：M / F1 / O / B / N / T / V / Esc 全部无反应）。所以先 NewFrame，再 PumpMessages。
        for (;;) {
            input.NewFrame();
            if (!window.PumpMessages()) break;

            // ── 全局热键 ──
            // Esc 分层：海图打开时先关图（HandleBack 返回 true 不退出），否则退出游戏
            if (input.WasPressed(VK_ESCAPE) && !renderer.HandleBack()) window.RequestQuit();
            if (input.WasPressed(VK_F1)) renderer.ToggleHud();
            if (input.WasPressed('V')) renderer.ToggleVsync();
            if (input.WasPressed('O')) renderer.ToggleOutline();
            if (input.WasPressed('B')) renderer.ToggleBloom();
            if (input.WasPressed('N')) renderer.ToggleSsao();
            if (input.WasPressed('T')) renderer.ToggleTaa();
            if (input.WasPressed(VK_F9)) renderer.DrillDeviceLost();   // 演练：手动重建一次 GPU 资源

            // ── 尺寸变化（最小化时暂停渲染，恢复后重建交换链） ──
            uint32_t newWidth = 0;
            uint32_t newHeight = 0;
            if (window.ConsumeResize(newWidth, newHeight) && !window.IsMinimized()) {
                renderer.Resize(newWidth, newHeight);
            }
            if (window.IsMinimized()) {
                Sleep(16);
                continue;
            }

            timer.Tick();

            const double submitStart = stopwatch.NowMs();
            try {
                // HUD 显示的是"上一帧"的 CPU 提交耗时（本帧尚未测完）
                si::FrameContext ctx{};
                ctx.cpuMs = lastCpuMs;
                ctx.fps = timer.Fps();
                ctx.totalSeconds = timer.TotalSeconds();
                ctx.deltaSeconds = static_cast<float>(timer.DeltaSeconds());
                ctx.input = &input;
                renderer.Frame(ctx);
                // V-27：bench（--bench / --bench-sweep）跑完所有组合后自动退出
                if (renderer.BenchFinished()) break;
                // 路线 C：开图期间关闭相机右键捕获，保证海图内右键删钉/左键点击拿到的是真实光标坐标
                window.SetCaptureEnabled(!renderer.WantsFreeCursor());
                // 原神式自由视角：游玩态持续捕获光标（鼠标移动直接转镜头）；海图/漫游自动释放光标
                window.SetActiveCapture(renderer.WantsMouseLook());
            } catch (const si::DeviceLostError& e) {
                si::LogWarn("设备丢失: %s，尝试恢复", e.what());
                renderer.HandleDeviceLost();
                continue;
            }
            lastCpuMs = stopwatch.NowMs() - submitStart;

            // 自动演练：每 90 帧触发一次 GPU 重建（共 3 次）
            if (drillRemaining > 0 && (++drillTicks % 90ull) == 30ull) {
                --drillRemaining;
                si::LogInfo("M7 演练：自动触发 GPU 重建（剩余 %d 次）", drillRemaining);
                renderer.DrillDeviceLost();
            }
        }

        renderer.Shutdown();
        window.Destroy();
    } catch (const std::exception& e) {
        si::LogError("致命错误: %s", e.what());
        const std::wstring wide = Utf8ToWide(e.what());
        MessageBoxW(nullptr, wide.c_str(), L"StylizedIsland 启动失败", MB_OK | MB_ICONERROR);
        exitCode = 1;
    }

    si::LogInfo("=== StylizedIsland 退出，code=%d ===", exitCode);
    si::LogShutdown();
    return exitCode;
}
