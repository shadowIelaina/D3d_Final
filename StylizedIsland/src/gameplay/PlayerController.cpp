#include "gameplay/PlayerController.h"

#include "gameplay/GameInput.h"
#include "scene/Terrain.h"
#include "world/WorldRuntime.h"

#include <algorithm>
#include <cmath>

namespace si {
namespace {

// P1 V-07：有 WorldRuntime 时用 QuerySurface（覆盖层/坡度/水深统一口径），否则退回纯 Terrain
inline float GroundHeight(const WorldRuntime* world, const Terrain& terrain, float x, float z) {
    return world ? world->QuerySurface(x, z).height : terrain.HeightAt(x, z);
}

}  // namespace

void PlayerController::Init(const Terrain& terrain) {
    // 出生点：岛心偏南（北=-Z），贴地形高度
    m_pose.x = 0.0f;
    m_pose.z = 30.0f;
    m_pose.y = GroundHeight(m_world, terrain, m_pose.x, m_pose.z);
    m_yaw = 0.0f;
    m_pose.yaw = m_yaw;
    m_pose.speed = 0.0f;
    m_pose.onGround = true;
    m_pose.inWater = false;
}

void PlayerController::TeleportTo(float x, float z, const Terrain& terrain) {
    m_pose.x = x;
    m_pose.z = z;
    m_pose.y = GroundHeight(m_world, terrain, x, z);
    m_pose.speed = 0.0f;
    m_pose.onGround = true;
    m_pose.inWater = false;
}

void PlayerController::FaceToward(float x, float z) {
    const float dx = x - m_pose.x;
    const float dz = z - m_pose.z;
    if (dx * dx + dz * dz > 1e-6f) {
        m_yaw = std::atan2(dx, dz);
        m_pose.yaw = m_yaw;
    }
}

void PlayerController::Update(float deltaSeconds, const GameActions& actions, const Terrain& terrain) {
    // ── 目标速度（走/跑） ──
    const float targetSpeed = actions.sprint ? kPlayerRunSpeed : kPlayerWalkSpeed;

    // ── 移动方向（相机 yaw 由相机侧算，这里用角色 yaw 简化；A-07 接入相机后改为相机 yaw） ──
    const float sy = std::sin(m_yaw);
    const float cy = std::cos(m_yaw);
    // moveZ > 0 = 前（角色 forward = (sin yaw, 0, cos yaw)）
    // moveX > 0 = 右
    const float moveLen = std::sqrt(actions.moveX * actions.moveX + actions.moveZ * actions.moveZ);
    if (moveLen > 1e-4f) {
        const float nx = actions.moveX / moveLen;
        const float nz = actions.moveZ / moveLen;
        // 期望位移（米）
        const float step = targetSpeed * deltaSeconds;
        const float dx = (nx * cy - nz * sy) * step;  // 右 + 前 旋转到世界
        const float dz = (nx * sy + nz * cy) * step;

        // ── 坡度阻挡：采样目标点法线，坡度角 > 38° 则不许走 ──
        const float nextX = m_pose.x + dx;
        const float nextZ = m_pose.z + dz;

        bool slopeOk = false;
        float nextH = 0.0f;
        float depth = 0.0f;
        if (m_world) {
            // P1 V-07：QuerySurface 统一给出坡度/水深/表面高度（与坡口行走同口径）
            const SurfaceInfo s = m_world->QuerySurface(nextX, nextZ);
            slopeOk = s.walkable;
            nextH = s.height;
            depth = s.depth;
        } else {
            const DirectX::XMFLOAT3 n = terrain.NormalAt(nextX, nextZ);
            // 坡度角 = acos(n.y)；n.y < cos(38°) 即过陡
            constexpr float kMaxSlopeCos = 0.788f;  // cos(38°) ≈ 0.788
            slopeOk = (n.y >= kMaxSlopeCos);
            nextH = terrain.HeightAt(nextX, nextZ);
            depth = kSeaLevel - nextH;  // 水深（负 = 在水上）
        }

        if (slopeOk) {
            // ── 台阶/涉水阻挡（简化）：高度差 > 0.45 m 或水深 > 0.8 m 则不许走 ──
            const float heightDelta = nextH - m_pose.y;
            const bool stepOk = std::abs(heightDelta) <= kStepHeight;
            const bool wadeOk = depth <= kPlayerWadeDepth;
            // P1 V-08：交互物 XZ 碰撞（未碎岩石 / 石灯 / 石块）；撞到则停在原地
            const bool hitObstacle = m_world && m_world->CollidesInteractable(nextX, nextZ, kPlayerRadius);
            if (stepOk && wadeOk && !hitObstacle) {
                m_pose.x = nextX;
                m_pose.z = nextZ;
                m_pose.y = nextH;
                m_pose.speed = targetSpeed;
                m_pose.onGround = nextH >= kSeaLevel;
                m_pose.inWater = (depth > 0.0f);
            } else {
                m_pose.speed = 0.0f;
            }
        } else {
            m_pose.speed = 0.0f;
        }
    } else {
        m_pose.speed = 0.0f;
        // 无输入时贴地（防漂浮）
        m_pose.y = GroundHeight(m_world, terrain, m_pose.x, m_pose.z);
        m_pose.onGround = m_pose.y >= kSeaLevel;
        m_pose.inWater = (kSeaLevel - m_pose.y) > 0.0f;
    }

    m_pose.yaw = m_yaw;
}

}  // namespace si
