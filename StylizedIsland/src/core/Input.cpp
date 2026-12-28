#include "core/Input.h"

#include <cstring>

namespace si {

void Input::NewFrame() {
    std::memset(m_pressed, 0, sizeof(m_pressed));
    std::memset(m_released, 0, sizeof(m_released));
    m_deltaX = 0.0f;
    m_deltaY = 0.0f;
    m_wheel = 0.0f;
    for (bool& b : m_mousePressed) b = false;
}

void Input::OnKeyDown(uint32_t vk) {
    if (vk >= kKeyCount) return;
    if (!m_down[vk]) m_pressed[vk] = true;
    m_down[vk] = true;
}

void Input::OnKeyUp(uint32_t vk) {
    if (vk >= kKeyCount) return;
    if (m_down[vk]) m_released[vk] = true;
    m_down[vk] = false;
}

bool Input::IsDown(int vk) const {
    return vk >= 0 && vk < kKeyCount && m_down[vk];
}

bool Input::WasPressed(int vk) const {
    return vk >= 0 && vk < kKeyCount && m_pressed[vk];
}

bool Input::WasReleased(int vk) const {
    return vk >= 0 && vk < kKeyCount && m_released[vk];
}

bool Input::AnyPressed() const {
    for (int i = 0; i < kKeyCount; ++i) {
        if (m_pressed[i]) return true;
    }
    for (bool p : m_mousePressed) {
        if (p) return true;
    }
    return m_wheel != 0.0f;
}

void Input::OnMouseMove(int x, int y) {
    m_mouseX = static_cast<float>(x);
    m_mouseY = static_cast<float>(y);
}

void Input::OnMouseDelta(float dx, float dy) {
    m_deltaX += dx;
    m_deltaY += dy;
}

void Input::OnMouseButton(int button, bool down) {
    if (button < 0 || button > 2) return;
    if (down && !m_mouseDown[button]) m_mousePressed[button] = true;
    m_mouseDown[button] = down;
}

void Input::OnWheel(float delta) {
    m_wheel += delta;
}

bool Input::MouseDown(int button) const {
    return button >= 0 && button <= 2 && m_mouseDown[button];
}

bool Input::MousePressed(int button) const {
    return button >= 0 && button <= 2 && m_mousePressed[button];
}

}  // namespace si
