#include "gameplay/BoatController.h"

#include "gameplay/GameInput.h"
#include "scene/Terrain.h"
#include "world/WorldRuntime.h"

#include <algorithm>
#include <cmath>

namespace si {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

namespace {
inline float WaterBottomHeight(const WorldRuntime* world, const Terrain& terrain, float x, float z) {
    return world ? world->QuerySurface(x, z).height : terrain.HeightAt(x, z);
}
}  // namespace

float BoatController::WrapAngle(float a) {
    while (a >= kPi) a -= kTwoPi;
    while (a < -kPi) a += kTwoPi;
    return a;
}

void BoatController::Init(const Terrain& terrain) {
    // 出生点：岛南岸水域（岛半径 172 m，出生点离岛心 200 m，保证在水里）
    m_pose.x = 0.0f;
    m_pose.z = 200.0f;
    // 朝向岛心：岛心在 (0,0,0)，出生点在 (0,0,200)，需要朝 -Z 方向
    // forward = (sin yaw, 0, cos yaw)；yaw=π → forward=(0,0,-1)=-Z ✓
    m_headingYaw = kPi;
    m_pose.yaw = m_headingYaw;
    m_speed = 0.0f;
    m_rudder = 0.0f;

    // 计算初始深度
    const float h = WaterBottomHeight(m_world, terrain, m_pose.x, m_pose.z);
    m_pose.depth = kSeaLevel - h;  // 水深（负 = 在水上）
    m_pose.grounded = (m_pose.depth < kBoatMinDepth);
}

void BoatController::PlaceAt(float x, float z, const Terrain& terrain) {
    m_pose.x = x;
    m_pose.z = z;
    // P1：码头迁到西南缓滩后水深余量小（dock 处 depth≈1.08，吃水 0.9）；船头朝离岛方向（外海），
    // 保证出生/重置后按 W 直接驶向深水，而不是一启动就顶到浅滩搁浅。forward = (sin yaw, cos yaw) 指向 (x,z) 外侧
    m_headingYaw = WrapAngle(std::atan2(x, z));
    m_pose.yaw = m_headingYaw;
    m_speed = 0.0f;
    m_rudder = 0.0f;
    const float h = WaterBottomHeight(m_world, terrain, x, z);
    m_pose.depth = kSeaLevel - h;
    m_pose.grounded = (m_pose.depth < kBoatMinDepth);
}

void BoatController::Update(float deltaSeconds, const GameActions& actions, const Terrain& terrain) {
    m_worldTime += deltaSeconds;

    // ── 1) 油门：W = 前进，S = 后退 ──
    float throttle = 0.0f;
    if (actions.moveZ > 0.1f) throttle = 1.0f;       // W
    if (actions.moveZ < -0.1f) throttle = -0.6f;     // S（后退慢）

    // ── 2) 舵角：A/D 平滑插值 ──
    const float targetRudder = actions.moveX * 1.0f;
    m_rudder += (targetRudder - m_rudder) * std::min(deltaSeconds * 3.0f, 1.0f);

    // ── 3) 惯性/阻力：目标速度 = throttle * kBoatMaxSpeed ──
    const float targetSpeed = throttle * kBoatMaxSpeed;
    m_speed += (targetSpeed - m_speed) * std::min(deltaSeconds * 1.5f, 1.0f);

    // ── 4) 航向：A/D 只改 headingYaw（乘 dt），不产生侧移 ──
    // 转向角速度随速（低速转不动，高速转得快）
    const float turnRate = m_rudder * (0.3f + std::abs(m_speed) * 0.15f);
    m_headingYaw = WrapAngle(m_headingYaw + turnRate * deltaSeconds);

    // ── 5) 位移：永远沿水平船头 forward，与相机 yaw/pitch 解耦 ──
    // forward = (sin headingYaw, 0, cos headingYaw) * BOAT_FORWARD_AXIS_Z
    const float step = m_speed * deltaSeconds;
    const float fwdX = std::sin(m_headingYaw) * BOAT_FORWARD_AXIS_Z;
    const float fwdZ = std::cos(m_headingYaw) * BOAT_FORWARD_AXIS_Z;
    const float dx = fwdX * step;
    const float dz = fwdZ * step;

    // ── 6) 吃水/搁浅：采样目标点水深 ──
    const float nextX = m_pose.x + dx;
    const float nextZ = m_pose.z + dz;
    const float h = WaterBottomHeight(m_world, terrain, nextX, nextZ);
    const float depth = kSeaLevel - h;  // 水深（负 = 在水上）
    const bool grounded = (depth < kBoatMinDepth);

    if (grounded) {
        // 搁浅：只允许倒车脱困（S 按住且 speed < 0）
        if (throttle < 0.0f && m_speed < 0.0f) {
            m_pose.x = nextX;
            m_pose.z = nextZ;
        } else {
            m_speed = 0.0f;  // 卡住
        }
    } else {
        m_pose.x = nextX;
        m_pose.z = nextZ;
    }

    // ── 7) 输出 Pose（yaw 用卷绕后的 headingYaw，供相机回正与模型渲染） ──
    m_pose.yaw = m_headingYaw;
    m_pose.speed = m_speed;
    m_pose.rudder = m_rudder;
    m_pose.depth = depth;
    m_pose.grounded = grounded;

    // ── 8) A-06 航迹采样：有航速且未搁浅时每 0.12 s 采一点（点即船位，点串成弧） ──
    const bool leavingWake = std::abs(m_speed) > kWakeMinSpeed && !grounded;
    if (leavingWake) {
        m_wakeTimer += deltaSeconds;
        while (m_wakeTimer >= kWakeSampleInterval) {
            m_wakeTimer -= kWakeSampleInterval;
            m_wake[m_wakeHead] = {m_pose.x, m_pose.z, m_worldTime, 0.0f};
            m_wakeHead = (m_wakeHead + 1) % kWakeMax;
            if (m_wakeCount < kWakeMax) ++m_wakeCount;
        }
    } else {
        // 停船/搁浅时不采样；预置计时器让重新起步立刻落第一点
        m_wakeTimer = kWakeSampleInterval;
    }
}

}  // namespace si
