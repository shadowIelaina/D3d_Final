#pragma once
// 键鼠输入：每帧 NewFrame() 清边沿状态，Window 负责把 Win32 消息灌进来
#include <cstdint>

namespace si {

class Input {
public:
    static constexpr int kKeyCount = 256;

    void NewFrame();

    // ── 键盘 ──
    void OnKeyDown(uint32_t vk);
    void OnKeyUp(uint32_t vk);
    bool IsDown(int vk) const;
    bool WasPressed(int vk) const;   // 本帧刚按下
    bool WasReleased(int vk) const;  // 本帧刚抬起
    // P2 V-14：本帧是否有任意键 / 鼠标键刚按下（或滚轮滚动）——开场运镜「任意键跳过」用
    bool AnyPressed() const;

    // ── 鼠标 ──
    void OnMouseMove(int x, int y);           // 未捕获时的绝对坐标
    void OnMouseDelta(float dx, float dy);    // 捕获模式下由 Window 计算
    void OnMouseButton(int button, bool down);
    void OnWheel(float delta);

    bool MouseDown(int button) const;  // 0=左 1=右 2=中
    bool MousePressed(int button) const;
    float MouseX() const { return m_mouseX; }
    float MouseY() const { return m_mouseY; }
    float MouseDeltaX() const { return m_deltaX; }
    float MouseDeltaY() const { return m_deltaY; }
    float Wheel() const { return m_wheel; }

private:
    bool m_down[kKeyCount] = {};
    bool m_pressed[kKeyCount] = {};
    bool m_released[kKeyCount] = {};

    bool m_mouseDown[3] = {};
    bool m_mousePressed[3] = {};
    float m_mouseX = 0.0f;
    float m_mouseY = 0.0f;
    float m_deltaX = 0.0f;
    float m_deltaY = 0.0f;
    float m_wheel = 0.0f;
};

}  // namespace si
