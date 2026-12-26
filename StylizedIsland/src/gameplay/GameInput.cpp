#include "gameplay/GameInput.h"

#include "core/Input.h"

#include <Windows.h>

namespace si {

GameActions GameInput::Poll(const Input& raw, bool mapOpen) const {
    GameActions a;

    // ── 移动轴（WASD；海图打开时冻结操控，不输出） ──
    if (!mapOpen) {
        const float fwd = (raw.IsDown('W') ? 1.0f : 0.0f) - (raw.IsDown('S') ? 1.0f : 0.0f);
        const float strafe = (raw.IsDown('D') ? 1.0f : 0.0f) - (raw.IsDown('A') ? 1.0f : 0.0f);
        a.moveX = strafe;
        a.moveZ = fwd;

        // 视角增量：RMB 按住时吃鼠标 delta
        if (raw.MouseDown(1)) {
            a.lookDeltaX = raw.MouseDeltaX();
            a.lookDeltaY = raw.MouseDeltaY();
        }
        a.zoom = raw.Wheel();

        a.sprint = raw.IsDown(VK_SHIFT) != 0;
        a.interactPressed = raw.WasPressed('E');      // P0 V-04：统一交互键 E（与 [E] 文案/契约一致；Orbit 的 Q/E 升降已移除）
        a.toggleCameraPressed = raw.WasPressed('C');
        a.resetPressed = raw.WasPressed('R');
    }

    // 海图开关与退出：任何时候都响应（C 的 NavOverlay 也要用）
    a.toggleMapPressed = raw.WasPressed('M');
    a.backPressed = raw.WasPressed(VK_ESCAPE);
    return a;
}

}  // namespace si
