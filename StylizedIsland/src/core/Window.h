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

    // 鼠标捕获（漫游 Orbit 拖拽旋转用：按住右键临时捕获，松开释放；游玩态持续捕获见下方 SetActiveCapture）
    void SetMouseCapture(bool enable);
    bool MouseCaptured() const { return m_captured; }
    // 捕获闸门（路线 C 海图用）：关闭后任何来源都不再捕获、光标立即归还；重新打开后恢复。
    // 主循环按 Renderer::WantsFreeCursor() 每帧同步。
    void SetCaptureEnabled(bool enable);
    // 原神式自由视角：游玩态持续捕获（隐藏光标 + Raw Input 相对增量），每帧由主循环按
    // Renderer::WantsMouseLook() 同步；海图/漫游/失焦时自动释放（失焦恢复后自动重新捕获）。
    void SetActiveCapture(bool enable);

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    void UpdateClientSize();
    void ApplyMouseCapture();

    HWND m_hwnd = nullptr;
    Input m_input;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    bool m_minimized = false;
    bool m_quit = false;
    bool m_resized = false;
    bool m_captured = false;
    bool m_captureEnabled = true;   // 闸门（海图打开时 false）
    bool m_activeCapture = false;   // 游玩态持续捕获（原神式鼠标自由视角）
    bool m_dragCapture = false;     // 右键/拖拽临时捕获（ roam Orbit 用）
    bool m_focused = false;         // 窗口有键盘焦点且在前台（失焦时强制释放捕获）
    bool m_rawMouse = false;        // Raw Input 鼠标已注册（失败则退回 WM_MOUSEMOVE 增量）
};

}  // namespace si
