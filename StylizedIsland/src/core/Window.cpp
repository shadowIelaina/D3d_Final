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

    // 原神式自由视角：注册 Raw Input 鼠标（拿未经系统鼠标加速的硬件相对增量；失败则退回 WM_MOUSEMOVE）
    RAWINPUTDEVICE rid{};
    rid.usUsagePage = 0x01;   // HID_USAGE_PAGE_GENERIC
    rid.usUsage = 0x02;       // HID_USAGE_GENERIC_MOUSE
    rid.dwFlags = 0;          // 仅前台窗口接收
    rid.hwndTarget = m_hwnd;
    m_rawMouse = RegisterRawInputDevices(&rid, 1, sizeof(rid)) == TRUE;
    if (m_rawMouse) {
        LogInfo("Raw Input 鼠标已启用（原神式鼠标自由视角）");
    } else {
        LogWarn("Raw Input 鼠标注册失败（err=%lu），退回 WM_MOUSEMOVE 增量", GetLastError());
    }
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

// 统一计算是否应该捕获光标：闸门开 + 窗口在前台有焦点 +（游玩持续捕获 或 右键拖拽捕获）
void Window::ApplyMouseCapture() {
    if (!m_hwnd) return;
    const bool foreground = m_focused && (GetForegroundWindow() == m_hwnd);
    const bool want = m_captureEnabled && foreground && (m_activeCapture || m_dragCapture);
    if (want == m_captured) return;
    m_captured = want;
    if (want) {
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

void Window::SetMouseCapture(bool enable) {
    m_dragCapture = enable;
    ApplyMouseCapture();
}

void Window::SetCaptureEnabled(bool enable) {
    if (m_captureEnabled == enable) return;
    m_captureEnabled = enable;
    if (!enable) m_dragCapture = false;   // 关闸门时同时清掉拖拽捕获（开图瞬间右键正按着）
    ApplyMouseCapture();
}

void Window::SetActiveCapture(bool enable) {
    m_activeCapture = enable;
    ApplyMouseCapture();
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

        case WM_SETFOCUS:
            m_focused = true;
            ApplyMouseCapture();
            return 0;

        case WM_KILLFOCUS:
            // 失焦时清空按键，避免"粘键"；同时归还光标（回到前台后主循环/WM_SETFOCUS 会自动重新捕获）
            m_focused = false;
            for (int vk = 0; vk < Input::kKeyCount; ++vk) m_input.OnKeyUp(vk);
            ApplyMouseCapture();
            return 0;

        case WM_INPUT: {
            // 原神式自由视角：Raw Input 鼠标相对增量（不受系统鼠标加速/边界影响）
            if (m_rawMouse) {
                RAWINPUT raw{};
                UINT size = sizeof(raw);
                if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lparam), RID_INPUT, &raw, &size,
                                    sizeof(RAWINPUTHEADER)) != static_cast<UINT>(-1) &&
                    raw.header.dwType == RIM_TYPEMOUSE && m_captured) {
                    const RAWMOUSE& rm = raw.data.mouse;
                    if ((rm.usFlags & MOUSE_MOVE_ABSOLUTE) == 0) {
                        m_input.OnMouseDelta(static_cast<float>(rm.lLastX), static_cast<float>(rm.lLastY));
                    }
                }
                return 0;
            }
            break;
        }

        case WM_MOUSEMOVE: {
            const int x = GET_X_LPARAM(lparam);
            const int y = GET_Y_LPARAM(lparam);
            if (m_captured) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                const int cx = (rc.right - rc.left) / 2;
                const int cy = (rc.bottom - rc.top) / 2;
                // Raw Input 已注册时增量由 WM_INPUT 提供；这里只负责把光标拉回窗口中心（防撞屏幕边缘）
                if (!m_rawMouse) {
                    m_input.OnMouseDelta(static_cast<float>(x - cx), static_cast<float>(y - cy));
                }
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
