#include "scene/Camera.h"

#include "core/Input.h"

#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace si {
namespace {
constexpr int kVkShift = 0x10;       // VK_SHIFT（不引入 windows.h）
constexpr float kMinPitch = 0.06f;   // 贴近水平
constexpr float kMaxPitch = 1.50f;   // 近乎垂直俯视
constexpr float kMinDistance = 45.0f;
constexpr float kMaxDistance = 1400.0f;
}  // namespace

void Camera::Reset() {
    m_target = XMFLOAT3(0.0f, 8.0f, 0.0f);
    m_yaw = 0.62f;
    m_pitch = 0.27f;      // ≈ 15.5°：地平线上方露出天空带（云穹与云团可见）
    m_distance = 400.0f;
}

XMFLOAT3 Camera::EyePosition() const {
    const float cp = std::cos(m_pitch);
    const float sp = std::sin(m_pitch);
    return XMFLOAT3(m_target.x + m_distance * cp * std::sin(m_yaw),
                    m_target.y + m_distance * sp,
                    m_target.z + m_distance * cp * std::cos(m_yaw));
}

void Camera::Update(const Input& input, float deltaSeconds, float aspect) {
    m_aspect = std::max(aspect, 0.05f);

    // ── 旋转：左键拖拽（绝对坐标差分）或右键捕获（增量） ──
    float dx = 0.0f;
    float dy = 0.0f;
    if (input.MouseDown(1)) {
        dx = input.MouseDeltaX();
        dy = input.MouseDeltaY();
    } else if (input.MouseDown(0)) {
        if (m_dragging) {
            dx = input.MouseX() - m_lastMouseX;
            dy = input.MouseY() - m_lastMouseY;
        }
        m_dragging = true;
        m_lastMouseX = input.MouseX();
        m_lastMouseY = input.MouseY();
    } else {
        m_dragging = false;
    }

    if (dx != 0.0f || dy != 0.0f) {
        // 单帧最大转角限制：窗口刚获得焦点/鼠标从窗口外移入时不会突然甩飞
        dx = std::clamp(dx, -80.0f, 80.0f);
        dy = std::clamp(dy, -80.0f, 80.0f);
        m_yaw -= dx * 0.0055f;
        m_pitch = std::clamp(m_pitch + dy * 0.0045f, kMinPitch, kMaxPitch);
    }

    // ── 滚轮推拉 ──
    const float wheel = input.Wheel();
    if (wheel != 0.0f) {
        m_distance = std::clamp(m_distance * std::exp(-wheel * 0.13f), kMinDistance, kMaxDistance);
    }

    // ── WASD / QE 平移（速度随视距缩放，远景也能快速移动） ──
    float speed = 30.0f + m_distance * 0.55f;
    if (input.IsDown(kVkShift)) speed *= 2.5f;
    const float step = speed * deltaSeconds;

    const float sy = std::sin(m_yaw);
    const float cy = std::cos(m_yaw);
    // 视线在地面的投影方向（从相机指向目标）
    const float fx = -sy;
    const float fz = -cy;

    if (input.IsDown('W')) { m_target.x += fx * step; m_target.z += fz * step; }
    if (input.IsDown('S')) { m_target.x -= fx * step; m_target.z -= fz * step; }
    if (input.IsDown('A')) { m_target.x -= fz * step; m_target.z += fx * step; }
    if (input.IsDown('D')) { m_target.x += fz * step; m_target.z -= fx * step; }
    if (input.IsDown('E')) m_target.y += step;
    if (input.IsDown('Q')) m_target.y -= step;

    // 注：M6 起 `R` 键（重置相机）由 Renderer 统一分发——调参面板打开时 `R` 是"复位当前项"，
    // 面板关闭时才是重置相机，见 Renderer::Frame。
}

XMMATRIX Camera::View() const {
    const XMFLOAT3 eye = EyePosition();
    return XMMatrixLookAtLH(XMVectorSet(eye.x, eye.y, eye.z, 1.0f),
                            XMVectorSet(m_target.x, m_target.y, m_target.z, 1.0f),
                            XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
}

XMMATRIX Camera::Proj() const {
    // 行向量约定：clip.x += jitterX * clip.w 等价于在 Z 行加上抖动（NDC 平移，w 不变）
    XMMATRIX p = XMMatrixPerspectiveFovLH(m_fovY, m_aspect, m_near, m_far);
    p.r[2].m128_f32[0] += m_jitterX;
    p.r[2].m128_f32[1] += m_jitterY;
    return p;
}

XMMATRIX Camera::ViewProj() const {
    return View() * Proj();
}

XMMATRIX Camera::ViewProjNoJitter() const {
    return View() * XMMatrixPerspectiveFovLH(m_fovY, m_aspect, m_near, m_far);
}

XMFLOAT3 Camera::Position() const {
    return EyePosition();
}

XMFLOAT3 Camera::Forward() const {
    const XMFLOAT3 eye = EyePosition();
    XMFLOAT3 d{m_target.x - eye.x, m_target.y - eye.y, m_target.z - eye.z};
    const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (len < 1e-5f) return XMFLOAT3(0.0f, 0.0f, 1.0f);
    return XMFLOAT3(d.x / len, d.y / len, d.z / len);
}

}  // namespace si
