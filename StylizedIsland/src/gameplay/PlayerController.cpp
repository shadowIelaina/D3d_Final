#include "gameplay/PlayerController.h"

#include "gameplay/GameInput.h"
#include "scene/Terrain.h"
#include "world/WorldRuntime.h"

#include <algorithm>
#include <cmath>

namespace si {
namespace {

constexpr float kPi = 3.14159265358979f;
// 角色转身响应（1/s，指数趋近移动方向）：≈0.12 s 转完 90°、≈0.19 s 转完 95% 的 180°，
// 与主流第三人称（塞尔达/原神/马里奥）"快速但不瞬移"的转身手感一致
constexpr float kTurnRate = 16.0f;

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
    m_vy = 0.0f;
}

void PlayerController::TeleportTo(float x, float z, const Terrain& terrain) {
    m_pose.x = x;
    m_pose.z = z;
    m_pose.y = GroundHeight(m_world, terrain, x, z);
    m_pose.speed = 0.0f;
    m_pose.onGround = true;
    m_pose.inWater = false;
    m_vy = 0.0f;
}

// P2 V-18：推块跟随——石块缓动时把同帧位移原样补给玩家（推的人跟着走，不会被甩在原地）。
//   规则与正常行走一致：目标点必须可站（坡度/水深）、台阶差 ≤ kStepHeight、不撞交互物；
//   任一不满足就不跟（宁可让石块自己滑走，也不把玩家推进水里/塞进坡里）。
bool PlayerController::Nudge(float dx, float dz, const Terrain& terrain) {
    if (dx * dx + dz * dz < 1e-8f) return false;
    const float nx = m_pose.x + dx;
    const float nz = m_pose.z + dz;
    float nextH = terrain.HeightAt(nx, nz);
    if (m_world) {
        const SurfaceInfo s = m_world->QuerySurface(nx, nz);
        if (!s.walkable) return false;
        if (m_world->CollidesInteractable(nx, nz, kPlayerRadius)) return false;
        nextH = s.height;
    }
    if (std::fabs(nextH - m_pose.y) > kStepHeight) return false;
    m_pose.x = nx;
    m_pose.z = nz;
    m_pose.y = nextH;
    m_pose.onGround = nextH >= kSeaLevel;
    m_pose.inWater = (kSeaLevel - nextH) > 0.0f;
    return true;
}

void PlayerController::FaceToward(float x, float z) {
    const float dx = x - m_pose.x;
    const float dz = z - m_pose.z;
    if (dx * dx + dz * dz > 1e-6f) {
        m_yaw = std::atan2(dx, dz);
        m_pose.yaw = m_yaw;
    }
}

void PlayerController::AirMove(float deltaSeconds, const GameActions& actions, const Terrain& terrain) {
    // ── 空中水平操控（批次1）：与地面同一套相机相对方向，保持走/跑速度可转向；
    //    不做坡度/台阶/涉水检查（空中越过它们），只挡交互物（未碎岩石/石灯/石块）──
    const float targetSpeed = (actions.sprint ? kPlayerRunSpeed : kPlayerWalkSpeed) * m_speedScale;
    const float moveLen = std::sqrt(actions.moveX * actions.moveX + actions.moveZ * actions.moveZ);
    if (moveLen > 1e-4f) {
        const float nx = actions.moveX / moveLen;
        const float nz = actions.moveZ / moveLen;
        const float sv = std::sin(m_viewYaw);
        const float cv = std::cos(m_viewYaw);
        const float dirX = nx * cv + nz * sv;
        const float dirZ = -nx * sv + nz * cv;
        const float step = targetSpeed * deltaSeconds;
        const float nextX = m_pose.x + dirX * step;
        const float nextZ = m_pose.z + dirZ * step;
        // 批次2 修复：空中同样不可穿入跳台侧壁（脚点低于台顶 −5 cm 时）——跳跃失败只会落在台旁，
        //   不会漂进台底卡进桥面网格；脚点高过台顶 −5 cm 后才放行（衔接落地穿越判定）
        const bool hitPadSide = m_world && m_world->CollidesJumpPad(nextX, nextZ, m_pose.y, 0.05f);
        // 批次2 修复⑤：空中不可横向钻入「表面高于脚 +6 cm」的地形——陡坡/山体当墙挡住。
        //   原先冲刺跳冲向 >40° 陡坡时地面抬升快过起跳上升，双脚落进坡面下，落地穿越判定永远不成立
        //   → 穿进山体无限下落。6 cm 与落地穿越容差同口径：≤40° 的坡照常可跳着上，更陡的当墙。
        const bool hitTerrain = m_world && m_world->QuerySurface(nextX, nextZ).height > m_pose.y + 0.06f;
        if (!(hitPadSide || hitTerrain || (m_world && m_world->CollidesInteractable(nextX, nextZ, kPlayerRadius)))) {
            m_pose.x = nextX;
            m_pose.z = nextZ;
            m_pose.speed = targetSpeed;
        } else {
            m_pose.speed = 0.0f;
        }

        // 空中同样平滑转身（与地面同一套最短弧指数趋近）
        const float targetYaw = std::atan2(dirX, dirZ);
        float dyaw = targetYaw - m_yaw;
        while (dyaw > kPi) dyaw -= 2.0f * kPi;
        while (dyaw < -kPi) dyaw += 2.0f * kPi;
        m_yaw += dyaw * (1.0f - std::exp(-kTurnRate * deltaSeconds));
        if (m_yaw > kPi) m_yaw -= 2.0f * kPi;
        if (m_yaw < -kPi) m_yaw += 2.0f * kPi;
    } else {
        m_pose.speed = 0.0f;
    }
}

void PlayerController::Update(float deltaSeconds, const GameActions& actions, const Terrain& terrain) {
    // ── 跳跃（批次1）：地面且不在水中时响应 Space 边沿 ──
    if (m_pose.onGround && !m_pose.inWater && actions.jumpPressed) {
        m_vy = kJumpLaunchSpeed;
        m_pose.onGround = false;
    }

    // ── 空中：重力积分 + 空中水平操控 + 落地判定 ──
    if (!m_pose.onGround) {
        const float prevY = m_pose.y;
        m_vy -= kJumpGravity * deltaSeconds;
        AirMove(deltaSeconds, actions, terrain);
        m_pose.y += m_vy * deltaSeconds;

        const float groundH = GroundHeight(m_world, terrain, m_pose.x, m_pose.z);
        // 批次2：只从上方穿越表面才落地——跳上石台/桥面时，若身体还在台顶之下（从台侧掠过），
        //   不能「吸附」到台顶；继续下落，落到下方真实地形。水面以下 = 落水（FallGuard 送回存档点）。
        //   6 cm 容差：空中进入跳台 footprint 的下限是「台顶 − 5 cm」（CollidesJumpPad 空中阈值），
        //   恰在台顶下 0~5 cm 进入后下落时，prevY 可能只略低于台顶——不留容差会穿过台顶落到虚空。
        // 批次2 修复⑤：地形（非跳台）不设「从上方穿越」门槛——下降穿过地表就贴上去落地，
        //   避免陡坡上 prevY 追不上坡面时穿进山体；跳台顶保留 6 cm 穿越容差防台底吸附。
        bool onPadTop = false;
        if (m_world) {
            const SurfaceKind k = m_world->QuerySurface(m_pose.x, m_pose.z).kind;
            onPadTop = (k == SurfaceKind::Stair || k == SurfaceKind::Bridge);
        }
        const bool crossOk = !onPadTop || prevY >= groundH - 0.06f;
        if (m_vy <= 0.0f && crossOk && m_pose.y <= groundH) {
            const bool landInWater = groundH < kSeaLevel;
            m_pose.y = groundH;
            m_vy = 0.0f;
            m_pose.onGround = !landInWater;
            m_pose.inWater = landInWater;
        }
        m_pose.yaw = m_yaw;
        return;
    }

    // ── 目标速度（走/跑） ──
    const float targetSpeed = (actions.sprint ? kPlayerRunSpeed : kPlayerWalkSpeed) * m_speedScale;

    const float moveLen = std::sqrt(actions.moveX * actions.moveX + actions.moveZ * actions.moveZ);
    if (moveLen > 1e-4f) {
        const float nx = actions.moveX / moveLen;
        const float nz = actions.moveZ / moveLen;

        // ── 移动方向：相对相机（第三人称标准 camera-relative） ──
        // viewYaw = 相机视线水平朝向（forward=(sin v, cos v)），左手系 right=(cos v, -sin v)。
        // W 永远朝相机前方、A/D 朝画面左右、S 朝相机走回来；不再绑定角色自身朝向（旧实现 yaw 不变
        // 导致只能沿初始 +Z 前后走，A/D 只是横移、角色永不转身）。
        const float sv = std::sin(m_viewYaw);
        const float cv = std::cos(m_viewYaw);
        const float dirX = nx * cv + nz * sv;    // 期望世界方向（单位向量）
        const float dirZ = -nx * sv + nz * cv;

        // 期望位移（米）
        const float step = targetSpeed * deltaSeconds;
        const float dx = dirX * step;
        const float dz = dirZ * step;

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

        // ── 台阶/涉水阻挡（简化）：高度差 > 0.45 m 或水深 > 0.8 m 则不许走 ──
        const float heightDelta = nextH - m_pose.y;
        const bool stepOk = std::abs(heightDelta) <= kStepHeight;
        const bool wadeOk = depth <= kPlayerWadeDepth;
        // P1 V-08：交互物 XZ 碰撞（未碎岩石 / 石灯 / 石块）；撞到则停在原地
        const bool hitObstacle = m_world && m_world->CollidesInteractable(nextX, nextZ, kPlayerRadius);
        // 批次2 修复：跳台侧壁——脚点比台顶低超过台阶高度（0.45 m）才算墙；≤0.45 m 的台缘可直接走上去
        //   （如桥 B 北侧 0.40 m 台阶），从台缘走下来也不会被侧壁带卡住
        const bool hitPadSide = m_world && m_world->CollidesJumpPad(nextX, nextZ, m_pose.y, kStepHeight);
        // 批次2：当前是否站在跳跃平台上（Stair/Bridge）——允许「迈出台缘」开始下落（跳台手感）；
        //   纯地形维持原规则（陡坡/崖边挡住），避免岸线坡口行为变化。
        bool onPlatform = false;
        if (m_world) {
            const SurfaceKind hereKind = m_world->QuerySurface(m_pose.x, m_pose.z).kind;
            onPlatform = (hereKind == SurfaceKind::Stair || hereKind == SurfaceKind::Bridge);
        }
        // P2 V-17：水线坡度通常 >38°，正常规则会让角色永远停在岸边、无法「落水」。
        //   这里只额外允许「朝下走进水里」的小落差（≤2 m）；真正落水后由 GameSession 的
        //   FallGuard 判定（水深 0.65 m 起）并在短表现后送回存档点，岸边浪花不触发。
        const bool waterEntry = (depth > 0.0f) && (nextH < m_pose.y) && (m_pose.y - nextH <= 2.0f);
        // 批次2：台缘迈出——目标点比脚低超过台阶高度且无障碍 → 转空中（vy=0 自然下落）
        const bool ledgeOff = !hitObstacle && !hitPadSide && onPlatform && (nextH < m_pose.y - kStepHeight);
        if (!hitObstacle && !hitPadSide && ((slopeOk && stepOk && wadeOk) || waterEntry)) {
            m_pose.x = nextX;
            m_pose.z = nextZ;
            m_pose.y = nextH;
            m_pose.speed = targetSpeed;
            m_pose.onGround = nextH >= kSeaLevel;
            m_pose.inWater = (depth > 0.0f);
        } else if (ledgeOff) {
            // 迈出台缘：位置照常推进，高度保持当前（悬空），交给下一帧的滞空分支落到底
            m_pose.x = nextX;
            m_pose.z = nextZ;
            m_pose.onGround = false;
            m_vy = 0.0f;
            m_pose.speed = targetSpeed;
            m_pose.inWater = false;
        } else {
            m_pose.speed = 0.0f;
        }

        // ── 朝向：平滑转向期望移动方向（最短弧指数趋近，帧率无关） ──
        // 即使被坡度/障碍挡住也转身面向推动方向（顶着岩石时角色朝向岩石而不是僵硬保持旧朝向）。
        // 位移仍按期望方向结算（与输入严格一致），朝向只做视觉转身，不引入额外侧滑/延迟。
        const float targetYaw = std::atan2(dirX, dirZ);   // forward=(sin yaw, cos yaw)
        float dyaw = targetYaw - m_yaw;
        while (dyaw > kPi) dyaw -= 2.0f * kPi;
        while (dyaw < -kPi) dyaw += 2.0f * kPi;
        m_yaw += dyaw * (1.0f - std::exp(-kTurnRate * deltaSeconds));
        if (m_yaw > kPi) m_yaw -= 2.0f * kPi;
        if (m_yaw < -kPi) m_yaw += 2.0f * kPi;
    } else {
        m_pose.speed = 0.0f;
        // 无输入时贴地（防漂浮）；批次2 保险：脚下表面比脚高出台阶以上（覆盖层/桥面在头顶）时不吸附，
        //   避免把台底的角色瞬移上台顶
        const float gh = GroundHeight(m_world, terrain, m_pose.x, m_pose.z);
        if (gh - m_pose.y <= kStepHeight) {
            m_pose.y = gh;
        }
        m_pose.onGround = m_pose.y >= kSeaLevel;
        m_pose.inWater = (kSeaLevel - m_pose.y) > 0.0f;
    }

    m_pose.yaw = m_yaw;
}

}  // namespace si
