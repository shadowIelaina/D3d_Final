#include "gameplay/PlayerController.h"

#include "gameplay/GameInput.h"
#include "scene/Terrain.h"

#include <algorithm>
#include <cmath>

namespace si {

void PlayerController::Init(const Terrain& terrain) {
    // 出生点：岛心偏南（北=-Z），贴地形高度
    m_pose.x = 0.0f;
    m_pose.z = 30.0f;
    m_pose.y = terrain.HeightAt(m_pose.x, m_pose.z);
    m_yaw = 0.0f;
    m_pose.yaw = m_yaw;
    m_pose.speed = 0.0f;
    m_pose.onGround = true;
    m_pose.inWater = false;
}

void PlayerController::TeleportTo(float x, float z, const Terrain& terrain) {
    m_pose.x = x;
    m_pose.z = z;
    m_pose.y = terrain.HeightAt(x, z);
    m_pose.speed = 0.0f;
    m_pose.onGround = true;
    m_pose.inWater = false;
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
        const DirectX::XMFLOAT3 n = terrain.NormalAt(nextX, nextZ);
        // 坡度角 = acos(n.y)；n.y < cos(38°) 即过陡
        constexpr float kMaxSlopeCos = 0.788f;  // cos(38°) ≈ 0.788
        if (n.y >= kMaxSlopeCos) {
            // ── 台阶/涉水阻挡（简化）：高度差 > 0.45 m 或水深 > 0.8 m 则不许走 ──
            const float nextH = terrain.HeightAt(nextX, nextZ);
            const float heightDelta = nextH - m_pose.y;
            const float depth = kSeaLevel - nextH;  // 水深（负 = 在水上）
            const bool stepOk = std::abs(heightDelta) <= kStepHeight;
            const bool wadeOk = depth <= kPlayerWadeDepth;
            if (stepOk && wadeOk) {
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
        m_pose.y = terrain.HeightAt(m_pose.x, m_pose.z);
        m_pose.onGround = m_pose.y >= kSeaLevel;
        m_pose.inWater = (kSeaLevel - m_pose.y) > 0.0f;
    }

    m_pose.yaw = m_yaw;
}

}  // namespace si
