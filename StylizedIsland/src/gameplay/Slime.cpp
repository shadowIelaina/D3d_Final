#include "gameplay/Slime.h"

#include "core/Log.h"
#include "scene/Terrain.h"
#include "world/IslandDesc.h"

#include <algorithm>
#include <cmath>

namespace si {

void SlimeSystem::Init(const IslandDesc& desc, const Terrain& terrain) {
    m_units.clear();
    m_pearls.clear();
    m_rewardCount = 0;
    m_islandId = static_cast<uint8_t>(desc.id);
    m_units.reserve(desc.slimes.size());
    for (size_t i = 0; i < desc.slimes.size(); ++i) {
        const SlimeDesc& sd = desc.slimes[i];
        SlimeUnit u;
        u.id = sd.id;
        u.homeX = sd.pos.x;
        u.homeZ = sd.pos.z;
        u.hp = sd.hp > 0 ? sd.hp : 2;
        u.maxHp = u.hp;
        u.yaw = static_cast<float>(i) * 1.3f;
        u.patrolT = static_cast<float>(i) * 1.7f;
        u.bobPhase = static_cast<float>(i) * 0.9f;
        PlaceUnit(u, terrain);
        m_units.push_back(u);
    }
    m_pearls.assign(desc.slimes.size(), SlimePearl{});
    for (size_t i = 0; i < m_units.size(); ++i) {
        LogInfo("[战斗] 蓝色史莱姆 %s @(%.1f, %.1f) 血量 %d", m_units[i].id.c_str(), m_units[i].x,
                m_units[i].z, m_units[i].hp);
    }
}

void SlimeSystem::Reset(const Terrain& terrain) {
    m_rewardCount = 0;
    for (size_t i = 0; i < m_units.size(); ++i) {
        SlimeUnit& u = m_units[i];
        u.x = u.homeX;
        u.z = u.homeZ;
        u.hp = u.maxHp;
        u.state = SlimeState::Alive;
        u.deadSeconds = 0.0f;
        u.hitFlash = 0.0f;
        u.knockVx = 0.0f;
        u.knockVz = 0.0f;
        u.patrolT = static_cast<float>(i) * 1.7f;
        PlaceUnit(u, terrain);
    }
    for (SlimePearl& p : m_pearls) p = SlimePearl{};
}

void SlimeSystem::PlaceUnit(SlimeUnit& u, const Terrain& terrain) {
    u.x = u.homeX;
    u.z = u.homeZ;
    u.y = terrain.HeightAt(u.x, u.z);
}

size_t SlimeSystem::AliveCount() const {
    size_t n = 0;
    for (const SlimeUnit& u : m_units) {
        if (u.state == SlimeState::Alive) ++n;
    }
    return n;
}

bool SlimeSystem::NearestAlive(float x, float z, float maxDist, float& outX, float& outZ, float& outDist) const {
    bool found = false;
    float best = maxDist * maxDist;
    for (const SlimeUnit& u : m_units) {
        if (u.state != SlimeState::Alive) continue;
        const float dx = u.x - x, dz = u.z - z;
        const float d2 = dx * dx + dz * dz;
        if (d2 <= best) {
            best = d2;
            outX = u.x;
            outZ = u.z;
            outDist = std::sqrt(d2);
            found = true;
        }
    }
    return found;
}

void SlimeSystem::Update(float deltaSeconds, const PlayerPose& player, bool playerActive, const Terrain& terrain,
                         std::vector<WorldEvent>& events) {
    float dt = deltaSeconds;
    if (!(dt > 0.0f)) dt = 0.0f;
    if (dt > 0.1f) dt = 0.1f;

    for (size_t i = 0; i < m_units.size(); ++i) {
        SlimeUnit& u = m_units[i];
        u.bobPhase += dt * 5.2f;
        if (u.hitFlash > 0.0f) u.hitFlash = std::max(0.0f, u.hitFlash - dt * 4.0f);

        if (u.state == SlimeState::Alive) {
            // ── 受击击退（指数衰减，不推进水里/陡坎）──
            const float kSpeed = std::sqrt(u.knockVx * u.knockVx + u.knockVz * u.knockVz);
            if (kSpeed > 0.05f) {
                const float nx = u.x + u.knockVx * dt;
                const float nz = u.z + u.knockVz * dt;
                const float h = terrain.HeightAt(nx, nz);
                if (h > 0.25f && std::fabs(h - u.y) <= 0.9f) {
                    u.x = nx;
                    u.z = nz;
                    u.y = h;
                }
                const float decay = std::exp(-7.0f * dt);
                u.knockVx *= decay;
                u.knockVz *= decay;
            } else {
                u.knockVx = 0.0f;
                u.knockVz = 0.0f;
            }

            // ── 行为：追击 / 锚点慢漂 ──
            const float dx = player.x - u.x;
            const float dz = player.z - u.z;
            const float dist = std::sqrt(dx * dx + dz * dz);
            float moveX = 0.0f, moveZ = 0.0f;
            float speed = kPatrolSpeed;

            if (playerActive && dist < kAggroRadius && dist > 1e-3f) {
                if (dist > kStopDist) {
                    moveX = dx / dist;
                    moveZ = dz / dist;
                    speed = kChaseSpeed;
                }
                u.yaw = std::atan2(dx, dz);   // 始终面向玩家
            } else {
                u.patrolT += dt;
                float tx = u.homeX + std::cos(u.patrolT * 0.45f) * 1.0f;
                float tz = u.homeZ + std::sin(u.patrolT * 0.37f) * 1.0f;
                const float th = terrain.HeightAt(tx, tz);
                const float homeH = terrain.HeightAt(u.homeX, u.homeZ);
                if (!(th > 0.25f && std::fabs(th - homeH) <= 0.7f)) {
                    tx = u.homeX;
                    tz = u.homeZ;
                }
                const float pdx = tx - u.x, pdz = tz - u.z;
                const float pd = std::sqrt(pdx * pdx + pdz * pdz);
                if (pd > 0.15f) {
                    moveX = pdx / pd;
                    moveZ = pdz / pd;
                    u.yaw = std::atan2(moveX, moveZ);
                }
            }

            if (moveX != 0.0f || moveZ != 0.0f) {
                const float nx = u.x + moveX * speed * dt;
                const float nz = u.z + moveZ * speed * dt;
                const float h = terrain.HeightAt(nx, nz);
                if (h > 0.25f && std::fabs(h - u.y) <= 0.8f) {
                    u.x = nx;
                    u.z = nz;
                    u.y = h;
                }
            }
        } else {
            u.deadSeconds += dt;
        }

        // ── 灵珠：掉落漂浮 → 玩家靠近吸附 → 拾取计入奖励 ──
        SlimePearl& p = m_pearls[i];
        if (!p.active) continue;
        p.age += dt;
        p.phase += dt * 3.0f;
        if (!playerActive) continue;
        const float pdx = player.x - p.x;
        const float pdz = player.z - p.z;
        const float pdist = std::sqrt(pdx * pdx + pdz * pdz);
        if (pdist < kPearlCollectRadius && std::fabs(player.y - p.y) <= 1.8f) {
            p.active = false;
            ++m_rewardCount;
            // 批次33：最后一颗灵珠改为推送「集齐四灵珠解锁新外观」事件（占据该次横幅位，避免与
            //   第 4 条「获得灵珠 ×4」互相顶掉队列）
            const bool lastPearl = (m_rewardCount == static_cast<uint32_t>(m_units.size()));
            WorldEvent e{};
            e.type = lastPearl ? EventType::SlimeOutfitUnlocked : EventType::SlimeDefeated;
            e.islandId = m_islandId;
            e.id = static_cast<uint16_t>(i);
            e.x = p.x;
            e.y = p.y;
            e.z = p.z;
            e.param = lastPearl ? 1.0f : static_cast<float>(m_rewardCount);
            events.push_back(e);
            LogInfo("[战斗] 拾取灵珠（史莱姆 %s）：灵珠 ×%u（%u / %zu）  移速倍率 ×%.2f", u.id.c_str(),
                    m_rewardCount, m_rewardCount, m_units.size(), MoveSpeedMultiplier());
            if (lastPearl) {
                LogInfo("[战斗] 四颗灵珠集齐 → 解锁新外观：灵珠神装 + 灵珠光环");
            }
        } else if (pdist < kPearlAttractRadius && pdist > 1e-3f) {
            const float step = std::min(pdist, 6.0f * dt);
            p.x += pdx / pdist * step;
            p.z += pdz / pdist * step;
            p.y = terrain.HeightAt(p.x, p.z) + 0.55f;
        }
    }
}

int SlimeSystem::Attack(float px, float py, float pz, float yaw, const Terrain& terrain, std::vector<WorldEvent>& events) {
    (void)events;
    const float fx = std::sin(yaw), fz = std::cos(yaw);
    int hits = 0;
    for (size_t i = 0; i < m_units.size(); ++i) {
        SlimeUnit& u = m_units[i];
        if (u.state != SlimeState::Alive) continue;
        const float dx = u.x - px, dz = u.z - pz;
        const float dist = std::sqrt(dx * dx + dz * dz);
        if (dist > kAttackRange + u.radius) continue;
        if (std::fabs(u.y - py) > kAttackMaxHeight) continue;
        if (dist > 0.05f && (dx * fx + dz * fz) / dist < kAttackArcCos) continue;

        u.hp -= 1;
        u.hitFlash = 1.0f;
        const float nx = dist > 0.05f ? dx / dist : fx;
        const float nz = dist > 0.05f ? dz / dist : fz;
        u.knockVx = nx * 7.0f;
        u.knockVz = nz * 7.0f;
        ++hits;
        if (u.hp <= 0) {
            u.hp = 0;
            u.state = SlimeState::Dead;
            u.deadSeconds = 0.0f;
            SlimePearl& p = m_pearls[i];
            p.active = true;
            p.x = u.x;
            p.z = u.z;
            p.y = terrain.HeightAt(u.x, u.z) + 0.55f;
            p.age = 0.0f;
            p.phase = u.bobPhase;
            LogInfo("[战斗] 蓝色史莱姆 %s 被击败 @(%.1f, %.1f) → 掉落灵珠", u.id.c_str(), u.x, u.z);
        } else {
            LogInfo("[战斗] 命中蓝色史莱姆 %s：hp %d/%d（击退）", u.id.c_str(), u.hp, u.maxHp);
        }
    }
    return hits;
}

}  // namespace si
