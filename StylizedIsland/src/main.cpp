// ─────────────────────────────────────────────────────────────
// StylizedIsland（风之屿）— 入口
// 原生 Win32 + D3D12，零第三方依赖；M0 里程碑：窗口 / 交换链 / 清屏 / HUD。
// ─────────────────────────────────────────────────────────────

#include <windows.h>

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
    si::LogInfo("=== StylizedIsland 启动（M6）===");

    int exitCode = 0;
    try {
        si::Window window;
        if (!window.Create(instance, L"StylizedIsland - Wind Isle (M6)", 1920, 1080)) {
            throw std::runtime_error("窗口创建失败");
        }

        si::Renderer renderer;
        renderer.Init(window.Handle(), window.ClientWidth(), window.ClientHeight());

        si::Timer timer;
        timer.Start();

        si::Input& input = window.GetInput();
        Stopwatch stopwatch;
        double lastCpuMs = 0.0;

        while (window.PumpMessages()) {
            input.NewFrame();

            // ── 全局热键 ──
            if (input.WasPressed(VK_ESCAPE)) window.RequestQuit();
            if (input.WasPressed(VK_F1)) renderer.ToggleHud();
            if (input.WasPressed('P')) renderer.ToggleTuningPanel();   // M6 调参面板（Tab/方向键/R/F5/F6/F7 在面板内）
            if (input.WasPressed('V')) renderer.ToggleVsync();
            if (input.WasPressed('O')) renderer.ToggleOutline();
            if (input.WasPressed('B')) renderer.ToggleBloom();
            if (input.WasPressed('N')) renderer.ToggleSsao();
            if (input.WasPressed('T')) renderer.ToggleTaa();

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
            } catch (const si::DeviceLostError& e) {
                si::LogWarn("设备丢失: %s，尝试恢复", e.what());
                renderer.HandleDeviceLost();
                continue;
            }
            lastCpuMs = stopwatch.NowMs() - submitStart;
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
