#include "scene/Camera.h"

#include "core/Input.h"
#include "scene/Terrain.h"

#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace si {
namespace {
constexpr int kVkShift = 0x10;       // VK_SHIFT（不引入 windows.h）
constexpr float kMinPitch = 0.06f;   // 漫游 Orbit：贴近水平
constexpr float kMaxPitch = 1.50f;   // 漫游 Orbit：近乎垂直俯视
// P0.5：Orbit 现在只在漫游镜头启用——下限放到 3 m（从 Follow 的 6 m 机位进入后一滚轮不会跳到 45 m）
constexpr float kMinDistance = 3.0f;
constexpr float kMaxDistance = 1400.0f;
constexpr float kRoamUpRate = 0.65f; // 漫游 Q/E 升降速度相对水平平移的比例
constexpr float kFollowMinDistance = 3.0f;
constexpr float kFollowMaxDistance = 20.0f;
// ── 原神式自由视角（Follow 相机）──
// 游玩态光标被窗口持续捕获：鼠标移动直接旋转镜头（无需按右键）；左右 ~0.18°/px、上下 ~0.15°/px。
// 灵敏度按 800~1600 DPI 鼠标调校（360° ≈ 2000 计数 ≈ 5~6 cm）；想更快/更慢改这两个常量即可。
constexpr float kFollowYawPerPixel = 0.0032f;
constexpr float kFollowPitchPerPixel = 0.0026f;
// 俯仰范围：可以抬头看天空（相机下沉到接近地面/水面，越界由 ClampFollowPitchToGround 抬回），也能俯视
constexpr float kFollowMinPitch = -0.30f;   // ≈ -17°（向上看）
constexpr float kFollowMaxPitch = 1.35f;    // ≈ +77°（向下看）
constexpr float kFollowGroundClearance = 0.35f;
// 航行时鼠标空闲 2.2 s 后镜头缓慢回到船尾背后（步行完全不回正：原神/旷野之息标准）
constexpr float kFollowBoatRecenterDelay = 2.2f;
constexpr float kFollowBoatRecenterRate = 2.5f;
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
    m_cinematic = false;   // V-14/V-15：正常落位即退出演出机位
    m_boating = boating;
    m_headingYaw = headingYaw;
    m_followYaw = headingYaw + 3.14159265f;   // 相机在目标背后
    m_followPitch = boating ? 0.30f : 0.27f;
    m_followDistance = boating ? 15.0f : 6.0f;
    m_mouseIdle = kFollowBoatRecenterDelay;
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
        m_mouseIdle = kFollowBoatRecenterDelay;
    }
}

// ── P0.5 漫游镜头：从当前 Follow 机位无缝接管 Orbit（支点/偏航/俯仰/视距全部沿用，不跳镜） ──
void Camera::EnterRoamFromFollow(const XMFLOAT3& target, float followYaw, float followPitch, float followDist) {
    m_mode = Mode::Orbit;
    m_cinematic = false;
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
    m_mouseIdle = 0.0f;
    m_dragging = false;
}

// ── P2 V-14/V-15：流程演出机位（开场推镜 / 登顶环绕） ──
void Camera::SetCinematicOrbit(const XMFLOAT3& target, float yaw, float pitch, float distance) {
    m_mode = Mode::Orbit;
    m_cinematic = true;
    m_target = target;
    m_yaw = yaw;
    m_pitch = std::clamp(pitch, 0.02f, kMaxPitch);
    m_distance = std::clamp(distance, 0.5f, kMaxDistance);
    m_dragging = false;
    m_lastMouseX = 0.0f;
    m_lastMouseY = 0.0f;
}

void Camera::EndCinematic() {
    m_cinematic = false;
    m_mode = Mode::Follow;
    // Orbit 字段跟随 Follow 状态：演出运镜的收束终点就是这里算出的机位，切回不跳镜
    m_target = m_followTarget;
    m_yaw = m_followYaw;
    m_pitch = m_followPitch;
    m_distance = m_followDistance;
    m_dragging = false;
    m_mouseIdle = 0.0f;
}

void Camera::FollowPose(XMFLOAT3& outEye, XMFLOAT3& outTarget) const {
    outTarget = m_followTarget;
    const float cp = std::cos(m_followPitch);
    const float sp = std::sin(m_followPitch);
    outEye = XMFLOAT3(outTarget.x + m_followDistance * cp * std::sin(m_followYaw),
                      outTarget.y + m_followDistance * sp,
                      outTarget.z + m_followDistance * cp * std::cos(m_followYaw));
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
    // ── 原神式鼠标自由视角：游玩态窗口持续捕获光标，鼠标移动直接转镜头（不需要按住右键）──
    const float rawDx = input.MouseDeltaX();
    const float rawDy = input.MouseDeltaY();
    if (rawDx != 0.0f || rawDy != 0.0f) {
        // 单帧钳制：防止窗口刚获得焦点 / 高回报率鼠标单帧巨大增量把镜头甩飞
        const float dx = std::clamp(rawDx, -200.0f, 200.0f);
        const float dy = std::clamp(rawDy, -200.0f, 200.0f);
        // 鼠标右移 → 镜头视角右转（2026-12-28 14:12 用户实机反馈：上一版方向反了，水平转向取反）
        // 约定：Eye = target + dist*(cp*sin(yaw), sp, cp*cos(yaw)) ⇒ 视线 viewYaw = yaw + π；
        // 而 forward = (sin v, cos v) 中 v 增大 = 朝屏幕右转，所以鼠标右移（dx>0）要让 yaw 增大。
        m_followYaw += dx * kFollowYawPerPixel;
        m_followPitch = std::clamp(m_followPitch + dy * kFollowPitchPerPixel, kFollowMinPitch, kFollowMaxPitch);
        m_mouseIdle = 0.0f;
    } else {
        m_mouseIdle += deltaSeconds;
    }

    // 步行：镜头完全交给玩家（不自动回正——否则鼠标转开视角后停步会被强行拉回背后，原神/塞尔达均不回正）。
    // 航行：鼠标空闲 2.2 s 后缓慢回到船尾背后（船用 A/D 转向时镜头自然跟船，同时随时可被鼠标打断）。
    if (m_boating && m_mouseIdle >= kFollowBoatRecenterDelay) {
        const float targetYaw = m_headingYaw + 3.14159265f;
        float delta = targetYaw - m_followYaw;
        while (delta > 3.14159265f) delta -= 6.2831853f;
        while (delta < -3.14159265f) delta += 6.2831853f;
        m_followYaw += delta * std::min(deltaSeconds * kFollowBoatRecenterRate, 1.0f);
    }

    // ── 滚轮推拉 ──
    const float wheel = input.Wheel();
    if (wheel != 0.0f) {
        m_followDistance = std::clamp(m_followDistance * std::exp(-wheel * 0.13f),
                                      kFollowMinDistance, kFollowMaxDistance);
    }

    // 俯仰不再每帧回拉到默认值（旧逻辑会把鼠标俯仰/滚轮缩放慢慢拉回去）；模式切换时由
    // SetFollowBoating / SetMode / SnapFollowBehind 直接设好默认俯仰与距离。
    ClampFollowPitchToGround();

    // ── 把 follow 状态同步到 Orbit 状态（EyePosition 用 m_yaw/m_pitch/m_distance/m_target） ──
    m_target = m_followTarget;
    m_yaw = m_followYaw;
    m_pitch = m_followPitch;
    m_distance = m_followDistance;
}

// 向上看（pitch < 0）时相机吊臂会下沉；若眼位低于「地形/水面 + 净空」，逐步抬回俯仰。
// 这是 Genshin 相机碰撞的简化版：只处理竖直方向穿地/入水，不做横向遮挡射线。
void Camera::ClampFollowPitchToGround() {
    m_followPitch = std::clamp(m_followPitch, kFollowMinPitch, kFollowMaxPitch);
    if (!m_terrain) return;
    for (int i = 0; i < 10; ++i) {
        const float cp = std::cos(m_followPitch);
        const float sp = std::sin(m_followPitch);
        const float ex = m_followTarget.x + m_followDistance * cp * std::sin(m_followYaw);
        const float ey = m_followTarget.y + m_followDistance * sp;
        const float ez = m_followTarget.z + m_followDistance * cp * std::cos(m_followYaw);
        const float floorY = std::max(m_terrain->HeightAt(ex, ez), 0.0f) + kFollowGroundClearance;
        if (ey >= floorY) break;
        m_followPitch = std::min(m_followPitch + 0.05f, kFollowMaxPitch);
    }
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
