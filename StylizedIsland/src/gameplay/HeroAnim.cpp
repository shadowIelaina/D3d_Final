// ─────────────────────────────────────────────────────────────
// HeroAnim 实现（P1.5 H-06）：Idle / Walk / Run 循环 + 交叉淡入，一次性动作混入混出
//   · 所有时间是「秒」，帧号 = 时间 × 12 fps（循环段对帧数取模，一次性段钳到末帧）
//   · 输出只有 4 个帧号 + 3 个系数，GPU 侧一条 lerp 链即可，主/描边/阴影三 Pass 共用
// ─────────────────────────────────────────────────────────────
#include "gameplay/HeroAnim.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace si {
namespace {

constexpr float kFps = 12.0f;

// 与 HeroClip 对齐的取表（越界保护）
const HeroClipDesc& ClipDesc(HeroClip c) {
    const size_t i = static_cast<size_t>(c);
    return kHeroClips[i < static_cast<size_t>(HeroClip::Count) ? i : 0];
}

}  // namespace

void HeroAnim::Reset() {
    m_baseClip = HeroClip::Idle;
    m_baseTime = 0.0f;
    m_prevClip = HeroClip::Idle;
    m_prevTime = 0.0f;
    m_baseMix = 1.0f;
    m_action = Action{};
    m_jumpPhase = JumpPhase::None;
    m_jumpTime = 0.0f;
    m_hidden = false;
    m_started = false;
    m_speed = 0.0f;
    Compose();
}

float HeroAnim::PlayRate(HeroClip clip, float speed) {
    if (clip == HeroClip::Walk) {
        const float r = speed / kWalkRef;
        return r < 0.6f ? 0.6f : (r > 1.5f ? 1.5f : r);
    }
    if (clip == HeroClip::Run) {
        const float r = speed / kRunRef;
        return r < 0.8f ? 0.8f : (r > 1.4f ? 1.4f : r);
    }
    return 1.0f;
}

HeroAnim::Layer HeroAnim::SampleLayer(HeroClip clip, float time) {
    const HeroClipDesc& d = ClipDesc(clip);
    if (d.frameCount == 0) return Layer{0, 0, 0.0f};

    float f = time * kFps;
    if (f < 0.0f) f = 0.0f;

    Layer out;
    if (d.loop) {
        const float n = static_cast<float>(d.frameCount);
        float local = std::fmod(f, n);
        const uint32_t i0 = static_cast<uint32_t>(local);
        const uint32_t i1 = (i0 + 1u) % d.frameCount;
        out.frac = local - static_cast<float>(i0);
        out.f0 = d.firstFrame + i0;
        out.f1 = d.firstFrame + i1;
    } else {
        const float last = static_cast<float>(d.frameCount - 1);
        const float local = f < last ? f : last;
        const uint32_t i0 = static_cast<uint32_t>(local);
        const uint32_t i1 = i0 + 1u < d.frameCount ? i0 + 1u : i0;
        out.frac = local - static_cast<float>(i0);
        out.f0 = d.firstFrame + i0;
        out.f1 = d.firstFrame + i1;
    }
    return out;
}

void HeroAnim::StartAction(HeroClip clip, bool hold) {
    m_action.clip = clip;
    m_action.time = 0.0f;
    m_action.active = true;
    m_action.fadingOut = false;
    m_action.holdLeft = hold ? kCheerHold : 0.0f;
    // 新动作直接以 kFadeIn 混入打断旧动作（权重保留当前值，保证不跳变）
    if (m_action.weight > 1.0f) m_action.weight = 1.0f;
}

void HeroAnim::UpdateAction(float dt) {
    if (!m_action.active) {
        if (m_action.weight > 0.0f) {
            m_action.weight -= dt / kFadeOut;
            if (m_action.weight <= 0.0f) {
                m_action.weight = 0.0f;
                m_action.active = false;
            }
        }
        return;
    }

    const HeroClipDesc& d = ClipDesc(m_action.clip);
    const float dur = (d.frameCount > 1) ? static_cast<float>(d.frameCount - 1) / kFps : 0.0f;
    m_action.time += dt;

    if (m_action.fadingOut) {
        m_action.weight -= dt / kFadeOut;
        if (m_action.weight <= 0.0f) {
            m_action.weight = 0.0f;
            m_action.active = false;
            m_action.fadingOut = false;
        }
        return;
    }

    // 混入
    m_action.weight += dt / kFadeIn;
    if (m_action.weight > 1.0f) m_action.weight = 1.0f;

    // 播完 → 停末帧 / 直接开始混出
    if (m_action.time >= dur) {
        if (m_action.holdLeft > 0.0f) {
            m_action.holdLeft -= dt;
            m_action.time = dur;   // 钳在末帧
            if (m_action.holdLeft <= 0.0f) m_action.fadingOut = true;
        } else {
            m_action.fadingOut = true;
        }
    }
}

void HeroAnim::Update(float deltaSeconds, const PlayerPose& pose, bool onFoot) {
    float dt = deltaSeconds;
    if (!(dt > 0.0f)) dt = 0.0f;
    if (dt > 0.1f) dt = 0.1f;   // 掉帧/切窗口时不做大幅跳变

    m_speed = pose.speed;

    if (!onFoot) {
        // 驾船 / 上下船过渡：角色隐藏（Renderer 把 scale 置 0），状态复位成待机
        m_hidden = true;
        m_action = Action{};
        m_baseClip = HeroClip::Idle;
        m_baseTime = 0.0f;
        m_prevClip = HeroClip::Idle;
        m_prevTime = 0.0f;
        m_baseMix = 1.0f;
        m_jumpPhase = JumpPhase::None;
        m_jumpTime = 0.0f;
        m_started = false;
        Compose();
        return;
    }

    if (m_hidden || !m_started) {
        // 从隐藏回到步行：直接落回 Idle，不做交叉淡入（避免从船上切回来时抽一帧）
        m_hidden = false;
        m_baseClip = HeroClip::Idle;
        m_baseTime = 0.0f;
        m_prevClip = HeroClip::Idle;
        m_prevTime = 0.0f;
        m_baseMix = 1.0f;
        m_jumpPhase = JumpPhase::None;
        m_jumpTime = 0.0f;
        m_started = true;
    }

    // ── 跳跃子状态机（批次1）：pose.onGround 边沿驱动 ──
    //   空中 = 离地且不在水中；落进深水（离地且 inWater）不播跳跃，直接收尾交给 FallGuard。
    const bool air = !pose.onGround && !pose.inWater;
    if (air && m_jumpPhase == JumpPhase::None) {
        m_jumpPhase = JumpPhase::Rise;   // 离地边沿（起跳或走落边缘）
        m_jumpTime = 0.0f;
    } else if (!pose.onGround && pose.inWater && m_jumpPhase != JumpPhase::None) {
        m_jumpPhase = JumpPhase::None;   // 落水：FallGuard 表现接管
        m_jumpTime = 0.0f;
    } else if (!air && m_jumpPhase != JumpPhase::None && m_jumpPhase != JumpPhase::Land) {
        m_jumpPhase = JumpPhase::Land;   // 落地边沿
        m_jumpTime = 0.0f;
    }
    // Rise 播完转滞空循环；Land 播完回基础循环（时长按剪辑帧数折算，帧号钳末帧）
    if (m_jumpPhase == JumpPhase::Rise) {
        m_jumpTime += dt;
        const float dur = static_cast<float>(kHeroClips[static_cast<size_t>(HeroClip::JumpStart)].frameCount - 1) / kFps;
        if (m_jumpTime >= dur) { m_jumpPhase = JumpPhase::Air; m_jumpTime = 0.0f; }
    } else if (m_jumpPhase == JumpPhase::Land) {
        m_jumpTime += dt;
        const float dur = static_cast<float>(kHeroClips[static_cast<size_t>(HeroClip::JumpLand)].frameCount - 1) / kFps;
        if (m_jumpTime >= dur) { m_jumpPhase = JumpPhase::None; m_jumpTime = 0.0f; }
    }

    // ── 基础循环段（跳跃段优先，否则按速度 Idle / Walk / Run）──
    HeroClip want = HeroClip::Idle;
    switch (m_jumpPhase) {
        case JumpPhase::Rise: want = HeroClip::JumpStart; break;
        case JumpPhase::Air:  want = HeroClip::JumpAir; break;
        case JumpPhase::Land: want = HeroClip::JumpLand; break;
        case JumpPhase::None:
            if (pose.speed >= kWalkMax) {
                want = HeroClip::Run;
            } else if (pose.speed >= kIdleEps) {
                want = HeroClip::Walk;
            }
            break;
    }

    if (want != m_baseClip) {
        m_prevClip = m_baseClip;
        m_prevTime = m_baseTime;
        m_baseClip = want;
        m_baseTime = 0.0f;
        m_baseMix = 0.0f;
    }

    const float rate = PlayRate(m_baseClip, pose.speed);
    m_baseTime += dt * rate;
    if (m_baseMix < 1.0f) {
        m_prevTime += dt * PlayRate(m_prevClip, pose.speed);
        m_baseMix += dt / kFadeState;
        if (m_baseMix > 1.0f) m_baseMix = 1.0f;
    }

    UpdateAction(dt);
    Compose();
}

void HeroAnim::Compose() {
    const Layer base = SampleLayer(m_baseClip, m_baseTime);

    if (m_action.active && m_action.weight > 0.0f) {
        const Layer act = SampleLayer(m_action.clip, m_action.time);
        m_pose.anim0 = DirectX::XMFLOAT4(static_cast<float>(base.f0), static_cast<float>(base.f1),
                                         base.frac, static_cast<float>(act.f0));
        m_pose.anim1 = DirectX::XMFLOAT4(static_cast<float>(act.f1), act.frac, m_action.weight, 0.0f);
        return;
    }

    if (m_baseMix < 1.0f) {
        // A = 旧 clip（继续走），B = 新 clip（从 0 帧起），mix 0→1
        const Layer prev = SampleLayer(m_prevClip, m_prevTime);
        m_pose.anim0 = DirectX::XMFLOAT4(static_cast<float>(prev.f0), static_cast<float>(prev.f1),
                                         prev.frac, static_cast<float>(base.f0));
        m_pose.anim1 = DirectX::XMFLOAT4(static_cast<float>(base.f1), base.frac, m_baseMix, 0.0f);
        return;
    }

    // 单姿态：B 层权重 0（帧号填 A 的，保证着色器读到的地址永远合法）
    m_pose.anim0 = DirectX::XMFLOAT4(static_cast<float>(base.f0), static_cast<float>(base.f1),
                                     base.frac, static_cast<float>(base.f0));
    m_pose.anim1 = DirectX::XMFLOAT4(static_cast<float>(base.f0), 0.0f, 0.0f, 0.0f);
}

void HeroAnim::NotifyInteract(const char* promptKey) {
    if (promptKey != nullptr && std::strcmp(promptKey, "BREAK") == 0) {
        StartAction(HeroClip::Chop, false);
    } else {
        StartAction(HeroClip::Interact, false);
    }
}

void HeroAnim::NotifyAttack() {
    StartAction(HeroClip::Chop, false);
}

void HeroAnim::NotifyCleared() {
    StartAction(HeroClip::Cheer, true);
}

// 只输出 ASCII：汉字字形由 UiText::Vocabulary() 统一收集，这里散写中文会缺字（显示成 '?'）
const char* HeroAnim::DebugLine(char* buf, int len) const {
    if (buf == nullptr || len <= 0) return "";
    const HeroClipDesc& d = ClipDesc(m_baseClip);
    const float baseFrame = std::fmod(m_baseTime * kFps, static_cast<float>(d.frameCount));
    if (m_hidden) {
        std::snprintf(buf, static_cast<size_t>(len), "hidden (boat)");
    } else if (m_action.active) {
        const HeroClipDesc& a = ClipDesc(m_action.clip);
        const float af = std::fmin(m_action.time * kFps, static_cast<float>(a.frameCount - 1));
        std::snprintf(buf, static_cast<size_t>(len), "%s f%.1f -> %s w%.2f", a.name,
                      static_cast<double>(af), d.name, static_cast<double>(m_action.weight));
    } else {
        std::snprintf(buf, static_cast<size_t>(len), "%s f%.1f  %.1f m/s", d.name,
                      static_cast<double>(baseFrame), static_cast<double>(m_speed));
    }
    return buf;
}

}  // namespace si
