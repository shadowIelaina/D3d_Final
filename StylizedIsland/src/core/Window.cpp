#include "core/Window.h"

#include <windowsx.h>

#include "core/Log.h"

namespace si {
namespace {
constexpr const wchar_t* kClassName = L"StylizedIslandWindowClass";
}

LRESULT CALLBACK Window::StaticWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->HandleMessage(hwnd, msg, wparam, lparam);
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

bool Window::Create(HINSTANCE instance, const wchar_t* title, uint32_t clientWidth, uint32_t clientHeight) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Window::StaticWndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;  // 由 D3D12 全屏接管，避免闪白
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        LogError("RegisterClassExW 失败, err=%lu", GetLastError());
        return false;
    }

    RECT rect{0, 0, static_cast<LONG>(clientWidth), static_cast<LONG>(clientHeight)};
    const DWORD style = WS_OVERLAPPEDWINDOW;
    AdjustWindowRect(&rect, style, FALSE);

    m_hwnd = CreateWindowExW(0, kClassName, title, style, CW_USEDEFAULT, CW_USEDEFAULT,
                             rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, instance, this);
    if (!m_hwnd) {
        LogError("CreateWindowExW 失败, err=%lu", GetLastError());
        return false;
    }

    m_width = clientWidth;
    m_height = clientHeight;
    ShowWindow(m_hwnd, SW_SHOW);
    UpdateWindow(m_hwnd);
    SetForegroundWindow(m_hwnd);
    SetFocus(m_hwnd);
    return true;
}

void Window::Destroy() {
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    UnregisterClassW(kClassName, GetModuleHandleW(nullptr));
}

bool Window::PumpMessages() {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) m_quit = true;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return !m_quit;
}

void Window::UpdateClientSize() {
    RECT rc{};
    if (!GetClientRect(m_hwnd, &rc)) return;
    const uint32_t w = static_cast<uint32_t>(rc.right - rc.left);
    const uint32_t h = static_cast<uint32_t>(rc.bottom - rc.top);
    if (w != m_width || h != m_height) {
        m_width = w;
        m_height = h;
        if (w > 0 && h > 0) m_resized = true;
    }
}

bool Window::ConsumeResize(uint32_t& width, uint32_t& height) {
    if (!m_resized) return false;
    m_resized = false;
    width = m_width;
    height = m_height;
    return true;
}

void Window::SetMouseCapture(bool enable) {
    if (enable && !m_captureEnabled) enable = false;   // 闸门关闭（海图打开等）：拒绝捕获，光标保持自由
    if (m_captured == enable) return;
    m_captured = enable;
    if (enable) {
        ShowCursor(FALSE);
        RECT rc{};
        GetClientRect(m_hwnd, &rc);
        POINT c{(rc.right - rc.left) / 2, (rc.bottom - rc.top) / 2};
        ClientToScreen(m_hwnd, &c);
        SetCursorPos(c.x, c.y);
    } else {
        ShowCursor(TRUE);
    }
}

void Window::SetCaptureEnabled(bool enable) {
    if (m_captureEnabled == enable) return;
    m_captureEnabled = enable;
    if (!enable) SetMouseCapture(false);   // 关闭闸门时立即归还光标（例如开图瞬间右键正按着）
}

LRESULT Window::HandleMessage(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_DESTROY:
            m_quit = true;
            PostQuitMessage(0);
            return 0;

        case WM_CLOSE:
            m_quit = true;
            return 0;

        case WM_SIZE:
            m_minimized = (wparam == SIZE_MINIMIZED);
            UpdateClientSize();
            return 0;

        case WM_ENTERSIZEMOVE:
            return 0;
        case WM_EXITSIZEMOVE:
            UpdateClientSize();
            return 0;

        case WM_KEYDOWN:
            // 过滤键盘自动重复（lParam bit30 = 上一帧按键状态）：
            // 按住不放时 Windows 连发 WM_KEYDOWN，边沿检测会把一次长按当成多次按下
            // （表现为 C 切相机来回翻转、F 拒绝日志刷屏）
            if (!(lparam & 0x40000000)) {
                m_input.OnKeyDown(static_cast<uint32_t>(wparam));
            }
            return 0;
        case WM_KEYUP:
            m_input.OnKeyUp(static_cast<uint32_t>(wparam));
            return 0;
        case WM_SYSKEYDOWN:
            // 屏蔽 ALT 进入菜单，F10 之类仍可用
            if (wparam == VK_F4) break;
            m_input.OnKeyDown(static_cast<uint32_t>(wparam));
            return 0;
        case WM_SYSKEYUP:
            m_input.OnKeyUp(static_cast<uint32_t>(wparam));
            return 0;

        case WM_KILLFOCUS:
            // 失焦时清空按键，避免"粘键"
            for (int vk = 0; vk < Input::kKeyCount; ++vk) m_input.OnKeyUp(vk);
            SetMouseCapture(false);
            return 0;

        case WM_MOUSEMOVE: {
            const int x = GET_X_LPARAM(lparam);
            const int y = GET_Y_LPARAM(lparam);
            if (m_captured) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                const int cx = (rc.right - rc.left) / 2;
                const int cy = (rc.bottom - rc.top) / 2;
                m_input.OnMouseDelta(static_cast<float>(x - cx), static_cast<float>(y - cy));
                POINT p{cx, cy};
                ClientToScreen(hwnd, &p);
                SetCursorPos(p.x, p.y);
                m_input.OnMouseMove(cx, cy);
            } else {
                m_input.OnMouseMove(x, y);
            }
            return 0;
        }

        case WM_LBUTTONDOWN: SetCapture(hwnd); m_input.OnMouseButton(0, true); return 0;
        case WM_LBUTTONUP: ReleaseCapture(); m_input.OnMouseButton(0, false); return 0;
        case WM_RBUTTONDOWN:
            m_input.OnMouseButton(1, true);
            SetMouseCapture(true);
            return 0;
        case WM_RBUTTONUP:
            m_input.OnMouseButton(1, false);
            SetMouseCapture(false);
            return 0;
        case WM_MBUTTONDOWN: m_input.OnMouseButton(2, true); return 0;
        case WM_MBUTTONUP: m_input.OnMouseButton(2, false); return 0;

        case WM_MOUSEWHEEL:
            m_input.OnWheel(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA);
            return 0;

        case WM_SETCURSOR:
            if (m_captured) {
                SetCursor(nullptr);
                return TRUE;
            }
            break;

        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

}  // namespace si
