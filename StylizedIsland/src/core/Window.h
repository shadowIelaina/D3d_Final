#pragma once
// Win32 窗口：客户区固定尺寸、消息泵、把键鼠消息转发给 Input
#include <windows.h>

#include <cstdint>

#include "core/Input.h"

namespace si {

class Window {
public:
    bool Create(HINSTANCE instance, const wchar_t* title, uint32_t clientWidth, uint32_t clientHeight);
    void Destroy();

    // false = 用户关闭窗口（应退出主循环）
    bool PumpMessages();

    HWND Handle() const { return m_hwnd; }
    uint32_t ClientWidth() const { return m_width; }
    uint32_t ClientHeight() const { return m_height; }
    bool IsMinimized() const { return m_minimized; }

    // 取出并清除"待处理尺寸变化"标志
    bool ConsumeResize(uint32_t& width, uint32_t& height);

    Input& GetInput() { return m_input; }
    void RequestQuit() { m_quit = true; }

    // 鼠标捕获（M1 起自由飞行相机使用；右键按下捕获，松开释放）
    void SetMouseCapture(bool enable);
    bool MouseCaptured() const { return m_captured; }
    // 捕获闸门（路线 C 海图用）：关闭后右键不再触发捕获、光标不再被居中隐藏，并立即释放已持有的捕获；
    // 重新打开后恢复原行为。主循环按 Renderer::WantsFreeCursor() 每帧同步。
    void SetCaptureEnabled(bool enable);

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    void UpdateClientSize();

    HWND m_hwnd = nullptr;
    Input m_input;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    bool m_minimized = false;
    bool m_quit = false;
    bool m_resized = false;
    bool m_captured = false;
    bool m_captureEnabled = true;
};

}  // namespace si
