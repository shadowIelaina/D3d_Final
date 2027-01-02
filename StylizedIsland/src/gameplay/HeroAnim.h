#pragma once
// ─────────────────────────────────────────────────────────────
// HeroAnim — 主角（KayKit Knight）动画状态机（P1.5 H-06）
//   · 纯逻辑，不碰 GPU、不 include 任何渲染头：可 --anim-sim 离线跑时间线
//   · 输出「A/B 两姿态各两帧 + 两个插值系数 + 混合权重」，喂给 shaders/common/HeroAnim.hlsl
//   · 数据来自 assets/hero.sihero（tools/bake_hero.py 烘焙），帧号是「绝对帧号」：
//       Idle 0..12 / Walking_A 13..25 / Running_A 26..35 / Interact 36..52 /
//       Chop 53..66 / Cheer 67..87 / Jump_Start 88..95 / Jump_Idle 96..108 / Jump_Land 109..117
//       （共 118 帧，12 fps）
//   · 与 dl 无关的常量都放这里，烘焙脚本与本文件必须同步（--hero-check 会核对）
// ─────────────────────────────────────────────────────────────
#include <DirectXMath.h>

#include <cstdint>

#include "gameplay/GameContract.h"

namespace si {

// hero.sihero 的顶点数 / 帧数：顶点着色器里 SI_HERO_VERT_COUNT / SI_HERO_FRAME_COUNT 必须等于这两个值
inline constexpr uint32_t kHeroVertexCount = 5227;
inline constexpr uint32_t kHeroFrameCount = 118;
static_assert(kHeroFrameCount == 118, "需同步 shaders/common/HeroAnim.hlsl 的 SI_HERO_FRAME_COUNT");
// 动画表是「块主序」：kind * (F*N) + frame * N + vid，kind = 0 位置 / 1 着色法线 / 2 描边平滑法线
// （不是按帧交错的 (frame*3+kind)*N —— 写成那样会让位置以 3 倍速前进并在后半段读到法线段）

enum class HeroClip : uint8_t {
    Idle = 0,
    Walk = 1,
    Run = 2,
    Interact = 3,
    Chop = 4,
    Cheer = 5,
    JumpStart = 6,
    JumpAir = 7,
    JumpLand = 8,
    Count = 9,
};

struct HeroClipDesc {
    const char* name;        // 与 sihero 里的 clip 名一致（仅调试/校验用）
    uint32_t firstFrame;     // 绝对帧号
    uint32_t frameCount;
    bool loop;
};
inline constexpr HeroClipDesc kHeroClips[static_cast<size_t>(HeroClip::Count)] = {
    {"Idle", 0, 13, true},
    {"Walking_A", 13, 13, true},
    {"Running_A", 26, 10, true},
    {"Interact", 36, 17, false},
    {"1H_Melee_Attack_Chop", 53, 14, false},
    {"Cheer", 67, 21, false},
    {"Jump_Start", 88, 8, false},     // 起跳（一次性，播完转滞空循环）
    {"Jump_Idle", 96, 13, true},      // 滞空循环
    {"Jump_Land", 109, 9, false},     // 落地（一次性，播完回 Idle/Walk/Run）
};

// 喂给 GPU 的两组 float4（对应 PerFrameConstants.heroAnim0 / heroAnim1）
//   anim0 = (A 帧 0, A 帧 1, A 插值系数, B 帧 0)
//   anim1 = (B 帧 1, B 插值系数, 混合权重 A→B, 保留)
// 顶点着色器：poseA = lerp(pos[A0], pos[A1], fA)；poseB = lerp(pos[B0], pos[B1], fB)；
//            结果 = lerp(poseA, poseB, mix)
struct HeroAnimPose {
    DirectX::XMFLOAT4 anim0{0.0f, 0.0f, 0.0f, 0.0f};
    DirectX::XMFLOAT4 anim1{0.0f, 0.0f, 0.0f, 0.0f};
};

class HeroAnim {
public:
    // 可调参数（集中在 .cpp 顶部，本文件只声明默认值）
    static constexpr float kIdleEps = 0.2f;      // 低于这个速度算待机（m/s）
    static constexpr float kWalkMax = 5.2f;      // 高于这个速度算跑（m/s）
    static constexpr float kFadeState = 0.12f;   // Idle↔Walk↔Run 交叉淡入时长（s）
    static constexpr float kFadeIn = 0.08f;      // 一次性动作混入时长（s）
    static constexpr float kFadeOut = 0.12f;     // 一次性动作混出时长（s）
    static constexpr float kWalkRef = 4.2f;      // Walk 播放速率基准（m/s）
    static constexpr float kRunRef = 6.4f;       // Run 播放速率基准（m/s）
    static constexpr float kCheerHold = 3.2f;    // Cheer 播完后停在末帧的时长（s，覆盖结算环绕运镜）

    void Reset();

    // 每帧推进。onFoot=false（驾船 / 上下船过渡）时角色隐藏，状态复位为 Idle。
    void Update(float deltaSeconds, const PlayerPose& pose, bool onFoot);

    // 一次性动作触发（H-07）：promptKey == "BREAK" → Chop，其余（LIGHT/PUSH/上下船）→ Interact
    void NotifyInteract(const char* promptKey);
    void NotifyAttack();    // 批次32：主角近战攻击 → Chop（1H_Melee_Attack_Chop）
    void NotifyCleared();   // 登顶通关 → Cheer

    HeroAnimPose Pose() const { return m_pose; }

    // 调试串（F1 面板 / --anim-sim）：返回 buf
    const char* DebugLine(char* buf, int len) const;

    bool Hidden() const { return m_hidden; }
    const char* BaseClipName() const { return kHeroClips[static_cast<size_t>(m_baseClip)].name; }
    float BaseTime() const { return m_baseTime; }
    bool OneShotActive() const { return m_action.active; }
    const char* OneShotName() const { return m_action.active ? kHeroClips[static_cast<size_t>(m_action.clip)].name : "-"; }
    float OneShotWeight() const { return m_action.weight; }

private:
    struct Layer {
        uint32_t f0 = 0;
        uint32_t f1 = 0;
        float frac = 0.0f;
    };

    // 批次1跳跃子状态（pose.onGround 边沿驱动；基础层走 Jump 剪辑，交叉淡入复用既有机制）
    enum class JumpPhase : uint8_t { None = 0, Rise, Air, Land };

    struct Action {
        HeroClip clip = HeroClip::Interact;
        float time = 0.0f;
        float weight = 0.0f;
        bool active = false;
        bool fadingOut = false;
        float holdLeft = 0.0f;   // >0 时停在末帧（Cheer）
    };

    static Layer SampleLayer(HeroClip clip, float time);
    static float PlayRate(HeroClip clip, float speed);
    void StartAction(HeroClip clip, bool hold);
    void UpdateAction(float dt);
    void Compose();

    HeroClip m_baseClip = HeroClip::Idle;
    float m_baseTime = 0.0f;
    HeroClip m_prevClip = HeroClip::Idle;
    float m_prevTime = 0.0f;
    float m_baseMix = 1.0f;    // 0 = 还是旧 clip，1 = 完全切到新 clip
    Action m_action{};
    JumpPhase m_jumpPhase = JumpPhase::None;   // 跳跃子状态
    float m_jumpTime = 0.0f;                   // 当前跳跃段已播秒数
    bool m_hidden = false;
    bool m_started = false;
    float m_speed = 0.0f;
    HeroAnimPose m_pose{};
};

}  // namespace si
