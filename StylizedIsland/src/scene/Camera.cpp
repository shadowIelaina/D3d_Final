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
// P0.5：Orbit 现在只在漫游镜头启用——下限放到 3 m（从 Follow 的 6 m 机位进入后一滚轮不会跳到 45 m）
constexpr float kMinDistance = 3.0f;
constexpr float kMaxDistance = 1400.0f;
constexpr float kRoamUpRate = 0.65f; // 漫游 Q/E 升降速度相对水平平移的比例
constexpr float kFollowReturnDelay = 1.2f;  // 松手 1.2 s 后回正到目标朝向
constexpr float kFollowMinDistance = 3.0f;
constexpr float kFollowMaxDistance = 20.0f;
}  // namespace

void Camera::Reset() {
    // A-07：R 重置视角 = 场景上方俯视角（岛心正上方高俯视，整岛尽收眼底）
    m_target = XMFLOAT3(0.0f, 0.0f, 0.0f);
    m_yaw = 0.62f;
    m_pitch = 1.25f;      // ≈ 71.6°：近顶视俯瞰
    m_distance = 420.0f;
}

void Camera::SnapFollowBehind(float headingYaw, bool boating) {
    m_mode = Mode::Follow;
    m_boating = boating;
    m_headingYaw = headingYaw;
    m_followYaw = headingYaw + 3.14159265f;   // 相机在目标背后
    m_followPitch = boating ? 0.30f : 0.27f;
    m_followDistance = boating ? 15.0f : 6.0f;
    m_returnTimer = kFollowReturnDelay;
    m_wasRMBHeld = false;
    m_dragging = false;
    // 同步到 Orbit 状态字段（EyePosition 读取这些值）
    m_target = m_followTarget;
    m_yaw = m_followYaw;
    m_pitch = m_followPitch;
    m_distance = m_followDistance;
}

void Camera::SetMode(Mode mode) {
    if (m_mode == mode) return;
    m_mode = mode;
    if (mode == Mode::Follow) {
        // 切到 Follow：航行模式直接对准船尾背后（headingYaw + 180°），不渐变避免停错角度；
        // 步行模式从当前 Orbit yaw 渐变，避免跳变。
        if (m_boating) {
            m_followYaw = m_headingYaw + 3.14159265f;
        } else {
            m_followYaw = m_yaw;
        }
        m_followPitch = m_boating ? 0.30f : 0.27f;  // 航行 ≈17° 平视船头航线；步行 ≈15°
        m_followDistance = m_boating ? 15.0f : 6.0f; // 航行拉远看船头；步行贴身
        m_returnTimer = kFollowReturnDelay;  // 不立即回正
        m_wasRMBHeld = false;
    }
}

// ── P0.5 漫游镜头：从当前 Follow 机位无缝接管 Orbit（支点/偏航/俯仰/视距全部沿用，不跳镜） ──
void Camera::EnterRoamFromFollow(const XMFLOAT3& target, float followYaw, float followPitch, float followDist) {
    m_mode = Mode::Orbit;
    m_target = target;
    m_yaw = followYaw;
    m_pitch = std::clamp(followPitch, kMinPitch, kMaxPitch);
    m_distance = std::clamp(followDist, kMinDistance, kMaxDistance);
    m_followTarget = target;
    // 进入机位存为 R 复位基准
    m_roamHomeTarget = m_target;
    m_roamHomeYaw = m_yaw;
    m_roamHomePitch = m_pitch;
    m_roamHomeDistance = m_distance;
    // 拖动中切换（Tab）时清掉拖拽状态，避免沿用上次鼠标坐标甩镜头
    m_dragging = false;
    m_lastMouseX = 0.0f;
    m_lastMouseY = 0.0f;
    m_wasRMBHeld = false;
}

void Camera::ResetRoamHome() {
    m_target = m_roamHomeTarget;
    m_yaw = m_roamHomeYaw;
    m_pitch = m_roamHomePitch;
    m_distance = m_roamHomeDistance;
    m_dragging = false;
}

void Camera::ExitRoamToFollow() {
    if (m_mode != Mode::Orbit) return;
    m_mode = Mode::Follow;
    // m_followYaw / m_followPitch / m_followDistance / m_followTarget 在漫游期间未被 UpdateOrbit 改动
    // → 下一帧 UpdateFollow 原位恢复进入前的跟拍机位（玩家位置/朝向未变，不跳镜）
    m_returnTimer = kFollowReturnDelay;
    m_wasRMBHeld = false;
    m_dragging = false;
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
    if (m_mode == Mode::Follow) {
        UpdateFollow(input, deltaSeconds);
    } else {
        UpdateOrbit(input, deltaSeconds);
    }
}

void Camera::UpdateOrbit(const Input& input, float deltaSeconds) {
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

    // ── WASD 平移 + P0.5 漫游 Q/E 升降（速度随视距缩放，远景也能快速移动） ──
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
    // P0.5：Q 降 / E 升（只属于漫游镜头；游玩态 E 是交互键，由 Play 模式分流）
    if (input.IsDown('E')) m_target.y += step * kRoamUpRate;
    if (input.IsDown('Q')) m_target.y -= step * kRoamUpRate;
    m_target.y = std::clamp(m_target.y, -20.0f, 400.0f);

    // P0.5：漫游中 R = 相机复位到进入漫游时的机位（不再回存档点 / 不再回默认全景）
    if (input.WasPressed('R')) ResetRoamHome();
}

void Camera::UpdateFollow(const Input& input, float deltaSeconds) {
    // ── RMB 环绕（增量） ──
    const bool rmbHeld = input.MouseDown(1);
    if (rmbHeld) {
        float dx = std::clamp(input.MouseDeltaX(), -80.0f, 80.0f);
        float dy = std::clamp(input.MouseDeltaY(), -80.0f, 80.0f);
        m_followYaw -= dx * 0.0055f;
        m_followPitch = std::clamp(m_followPitch + dy * 0.0045f, kMinPitch, kMaxPitch);
        m_returnTimer = 0.0f;  // 按住时不回正
    } else {
        m_returnTimer += deltaSeconds;

        // 风之杖标准：相机刚性跟随目标（船）背后。
        // EyePosition：eye = target + dist*(cos(pitch)*sin(m_yaw), sin(pitch), cos(pitch)*cos(m_yaw))
        // 相机要在船尾背后（-forward 方向）→ m_yaw = headingYaw + π。
        // 注：模型本地船头轴为 +X（实测两次对拍确认，与 ±Z 相差 90°），
        //     渲染时由 BOAT_MODEL_YAW_OFFSET 校正，headingYaw 始终表示"船头世界朝向"。
        const float targetYaw = m_headingYaw + 3.14159265f;
        float delta = targetYaw - m_followYaw;
        while (delta > 3.14159265f) delta -= 6.2831853f;
        while (delta < -3.14159265f) delta += 6.2831853f;

        if (m_boating) {
            m_followYaw += delta * std::min(deltaSeconds * 8.0f, 1.0f);
        } else {
            // 第三人称转向修复：步行态只在「没有移动输入」时回正到角色背后（停步 / 站立 / 交互面向后）。
            // 移动中保持玩家当前视角：输入相对相机 + 相机追着角色朝向转会形成自激绕圈（按 A/D 变转圈）。
            // 停步后相机再拍到角色背后 → 下一段 W 自然沿新朝向走，符合主流第三人称手感。
            if (!m_followMoving && m_returnTimer >= kFollowReturnDelay) {
                m_followYaw += delta * std::min(deltaSeconds * 4.0f, 1.0f);
            }
        }
    }
    m_wasRMBHeld = rmbHeld;

    // ── 滚轮推拉 ──
    const float wheel = input.Wheel();
    if (wheel != 0.0f) {
        m_followDistance = std::clamp(m_followDistance * std::exp(-wheel * 0.13f),
                                      kFollowMinDistance, kFollowMaxDistance);
    }

    // ── 航行/步行切换时平滑过渡到预设距离与俯视角 ──
    const float desiredPitch = m_boating ? 0.30f : 0.27f;  // 航行 ≈17°；步行 ≈15°
    const float desiredDist  = m_boating ? 15.0f : 6.0f;
    m_followPitch += (desiredPitch - m_followPitch) * std::min(deltaSeconds * 3.0f, 1.0f);
    m_followDistance += (desiredDist - m_followDistance) * std::min(deltaSeconds * 3.0f, 1.0f);

    // ── 把 follow 状态同步到 Orbit 状态（EyePosition 用 m_yaw/m_pitch/m_distance/m_target） ──
    m_target = m_followTarget;
    m_yaw = m_followYaw;
    m_pitch = m_followPitch;
    m_distance = m_followDistance;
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
