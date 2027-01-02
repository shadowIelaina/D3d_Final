#pragma once
// ─────────────────────────────────────────────────────────────
// Slime — 支线蓝色史莱姆（批次32）
//   · 纯逻辑（不碰 GPU），由 GameSession 每帧驱动；Renderer / Props 只读 Units()/Pearls() 做可视同步
//   · 史莱姆数据来自 island_01.ini 的 [slime.01] …（位置/血量），全部摆在 605 m 支线「环岛巡礼」路面上
//   · 行为：待机在锚点附近慢漂 → 玩家靠近 8 m 内追击并停在 1.15 m 外 → 被主角攻击（扇形近战）命中掉血、
//     受击后退、血尽消失并掉落「灵珠」；灵珠被玩家靠近吸附拾取 → 奖励计数 +1 + 世界事件横幅
//   · 史莱姆不造成伤害、不阻挡行走（不影响主线 / auto-walk / 跳跃自检）
// ─────────────────────────────────────────────────────────────
#include "gameplay/GameContract.h"

#include <cstdint>
#include <string>
#include <vector>

namespace si {

class Terrain;
struct IslandDesc;

enum class SlimeState : uint8_t { Alive = 0, Dead = 1 };

struct SlimeUnit {
    std::string id;
    float homeX = 0.0f, homeZ = 0.0f;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float yaw = 0.0f;
    float bobPhase = 0.0f;
    int hp = 2;
    int maxHp = 2;
    SlimeState state = SlimeState::Alive;
    float deadSeconds = 0.0f;   // 死亡后经过秒数（视觉缩没用）
    float hitFlash = 0.0f;      // 受击鼓胀 1 → 0
    float knockVx = 0.0f, knockVz = 0.0f;
    float patrolT = 0.0f;
    float radius = 0.55f;
};

struct SlimePearl {
    bool active = false;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float age = 0.0f;
    float phase = 0.0f;
};

class SlimeSystem {
public:
    static constexpr float kAggroRadius = 8.0f;        // 玩家进入此半径开始追击
    static constexpr float kChaseSpeed = 1.7f;         // 追击速度（m/s）
    static constexpr float kPatrolSpeed = 0.9f;        // 待机慢漂速度
    static constexpr float kStopDist = 1.15f;          // 追到玩家身边停住
    static constexpr float kAttackRange = 2.6f;        // 主角攻击距离（米，含史莱姆半径前的中心距上限）
    static constexpr float kAttackArcCos = 0.26f;      // 扇形半角 ≈75°（cos）
    static constexpr float kAttackMaxHeight = 2.0f;    // 垂直可命中高差（米）
    static constexpr float kPearlAttractRadius = 4.0f; // 灵珠吸附半径
    static constexpr float kPearlCollectRadius = 0.9f; // 灵珠拾取半径

    void Init(const IslandDesc& desc, const Terrain& terrain);
    void Reset(const Terrain& terrain);

    // 每帧推进（AI / 击退 / 灵珠吸附拾取）；playerActive=false 时史莱姆只待机、不追不拾
    void Update(float deltaSeconds, const PlayerPose& player, bool playerActive, const Terrain& terrain,
                std::vector<WorldEvent>& events);

    // 主角近战判定：以 (px,pz) 为原点、yaw 朝向的扇形（距离 kAttackRange、±75°）内的史莱姆各扣 1 血，
    //   返回命中数（击杀会掉落灵珠）
    int Attack(float px, float py, float pz, float yaw, const Terrain& terrain, std::vector<WorldEvent>& events);

    // 最近存活史莱姆（自动面向用；没找到返回 false）
    bool NearestAlive(float x, float z, float maxDist, float& outX, float& outZ, float& outDist) const;

    const std::vector<SlimeUnit>& Units() const { return m_units; }
    const std::vector<SlimePearl>& Pearls() const { return m_pearls; }
    size_t Total() const { return m_units.size(); }
    size_t AliveCount() const;
    uint32_t RewardCount() const { return m_rewardCount; }
    // 批次33：每颗灵珠移速 +25%（4 颗 = ×2.0）
    float MoveSpeedMultiplier() const { return 1.0f + 0.25f * static_cast<float>(m_rewardCount); }
    // 批次33：集齐全部灵珠解锁新外观奖励（灵珠神装 + 光环）
    bool AppearanceUnlocked() const { return !m_units.empty() && m_rewardCount >= m_units.size(); }

private:
    void PlaceUnit(SlimeUnit& u, const Terrain& terrain);

    std::vector<SlimeUnit> m_units;
    std::vector<SlimePearl> m_pearls;   // 与 m_units 同下标：每只史莱姆对应一颗灵珠
    uint32_t m_rewardCount = 0;
    uint8_t m_islandId = 0;
};

}  // namespace si
