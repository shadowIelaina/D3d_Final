#include "gameplay/GameInput.h"

#include "core/Input.h"

#include <Windows.h>

namespace si {

GameActions GameInput::Poll(const Input& raw, bool mapOpen, bool roam) const {
    GameActions a;

    // P0.5：Tab 开关在两种状态下都要能读到（能否切换由 GameSession 按海图/过渡态判定）
    a.roamTogglePressed = raw.WasPressed(kRoamToggleVk);
    a.backPressed = raw.WasPressed(VK_ESCAPE);

    // ── 漫游镜头：所有游玩键位失效（E 升降 / WASD 平移 / 拖拽 / 滚轮 / R 复位由 Camera::UpdateOrbit 读原始输入），
    //    这里只留 Tab（退出）与 Esc（HandleBack 分层）；M / E / R 存档都不输出 ──
    if (roam) {
        return a;
    }

    // ── 移动轴（WASD；海图打开时冻结操控，不输出） ──
    if (!mapOpen) {
        const float fwd = (raw.IsDown('W') ? 1.0f : 0.0f) - (raw.IsDown('S') ? 1.0f : 0.0f);
        const float strafe = (raw.IsDown('D') ? 1.0f : 0.0f) - (raw.IsDown('A') ? 1.0f : 0.0f);
        a.moveX = strafe;
        a.moveZ = fwd;

        // 视角增量字段保留契约；实际镜头由 Camera::UpdateFollow 直接读 Input 鼠标增量（原神式自由视角，无需按住右键）
        if (raw.MouseDown(1)) {
            a.lookDeltaX = raw.MouseDeltaX();
            a.lookDeltaY = raw.MouseDeltaY();
        }
        a.zoom = raw.Wheel();

        a.sprint = raw.IsDown(VK_SHIFT) != 0;
        a.jumpPressed = raw.WasPressed(VK_SPACE) != 0;   // 跳跃（地面起跳；空中/水中由 PlayerController 忽略）
        a.interactPressed = raw.WasPressed('E');   // P0 V-04：统一交互键 E（与 [E] 文案/契约一致）
        a.attackPressed = raw.WasPressed('J') || raw.MousePressed(0);   // 批次32：J / 鼠标左键 近战攻击
        a.resetPressed = raw.WasPressed('R');      // 回最近存档点（漫游态不输出）
    }

    // 海图开关：任何时候都响应（C 的 NavOverlay 演示源也要用；海图打开时 Tab 由 GameSession 忽略）
    a.toggleMapPressed = raw.WasPressed('M');
    return a;
}

}  // namespace si
