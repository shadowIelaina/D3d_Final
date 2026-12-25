// ─────────────────────────────────────────────────────────────
// StylizedIsland（风之屿）— 入口
// 原生 Win32 + D3D12，零第三方依赖；M0 里程碑：窗口 / 交换链 / 清屏 / HUD。
// ─────────────────────────────────────────────────────────────

#include <windows.h>

#include <cwchar>
#include <string>

#include "core/Log.h"
#include "core/Timer.h"
#include "core/Window.h"
#include "render/Renderer.h"

namespace {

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
                // 路线 C：开图期间关闭相机右键捕获，保证海图内右键删钉/左键点击拿到的是真实光标坐标
                window.SetCaptureEnabled(!renderer.WantsFreeCursor());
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
