#pragma once
// ─────────────────────────────────────────────────────────────
// FallRespawn — P2 V-17：落水 / 走出关卡边界 / 掉出世界 → 回当前存档点
//
// 纯逻辑、不持有任何存档坐标（可用 --flow-sim 离线跑）：
//   · FallGuard：水深滞回（0.65 m 入 / 0.40 m 出）+ 连续 0.35 s 才判定 + 重生后 0.8 s 豁免，
//     避免岸边水线反复触发；越界 / 掉出世界的优先级高于落水。
//   · ResolveSaveStandPos：与 `R` 回存档点共用同一套「存档点 → 站位」解析（灯位权威 + 灯体避让），
//     不新增第二份存档状态。
// 呈现（角色下沉 / 镜头轻晃）在 GameSession/Renderer，时长与幅度常量也在这里统一定义。
// ─────────────────────────────────────────────────────────────

#include <cmath>
#include <cstddef>
#include <cstdint>

#include "gameplay/GameContract.h"
#include "world/Interactable.h"

namespace si {

enum class FallReason : uint8_t {
    None = 0,
    Water = 1,    // 落水：脚下水深超过可涉水安全线且持续
    Bounds = 2,   // 走出岛域边界
    Void = 3,     // 掉出世界（y 低于世界底面 / 非有限值）
    JumpFail = 4, // 批次10：平台跳跃失败（掉进断桥地裂 / 连跳断沟）→ 回最新已点亮存档点
};

inline const char* FallReasonName(FallReason reason) {
    switch (reason) {
        case FallReason::Water: return "WATER";
        case FallReason::Bounds: return "BOUNDS";
        case FallReason::Void: return "VOID";
        case FallReason::JumpFail: return "JUMPFAIL";
        default: return "NONE";
    }
}

// 水深阈值（米，正 = 水深）：0.65 m 入（大腿/腰），退到 0.40 m（小腿）以下才清滞回。
// 水线本身常被坡度挡住，PlayerController 允许「朝下走进水里」的小落差；入水后到 0.65 m
// 并持续 0.35 s 才判定落水，岸边浅浪（≤0.4 m）不会反复触发。
inline constexpr float kFallDepthIn = kPlayerWadeDepth - 0.15f;
inline constexpr float kFallDepthOut = kPlayerWadeDepth - 0.40f;
inline constexpr float kFallHoldSeconds = 0.35f;         // 连续不安全才判定（岸边浪花/贴边抖动不触发）
inline constexpr float kFallGraceSeconds = 0.80f;        // 重生后豁免，避免连续帧重复触发
inline constexpr float kFallVoidY = kSeaLevel - 30.0f;   // 地形最低海床 -15 m，正常站立到不了这里
inline constexpr float kFallBoundsMargin = 1.0f;         // 离岛域边缘 1 m 内算越界
inline constexpr float kFallRespawnSeconds = 0.55f;      // 表现时长：角色下沉 + 镜头轻晃
inline constexpr float kFallSinkDepth = 0.90f;           // 角色下沉幅度（米）
inline constexpr float kLanternStandOffset = 1.4f;       // 存档点与石灯重合时的站位避让（与 R 同源）

class FallGuard {
public:
    void Reset() { *this = FallGuard{}; }

    // 每帧喂环境判定，返回「本帧刚触发」的原因（触发后需 OnRespawned 才重新武装）。
    // waterDepth：海平面 - 脚下高度（正 = 水深，米）；outsideBounds / belowWorld 由调用方按岛域判定。
    FallReason Update(float deltaSeconds, float waterDepth, bool outsideBounds, bool belowWorld) {
        if (deltaSeconds <= 0.0f || m_fired) return FallReason::None;
        if (m_graceSeconds > 0.0f) {
            m_graceSeconds -= deltaSeconds;
            m_unsafeSeconds = 0.0f;
            return FallReason::None;
        }

        // 水深滞回：入水看 kFallDepthIn，离水要退到 kFallDepthOut 才算安全
        if (waterDepth >= kFallDepthIn) {
            m_wet = true;
        } else if (waterDepth <= kFallDepthOut) {
            m_wet = false;
        }

        FallReason reason = FallReason::None;
        if (belowWorld) {
            reason = FallReason::Void;
        } else if (outsideBounds) {
            reason = FallReason::Bounds;
        } else if (m_wet) {
            reason = FallReason::Water;
        }
        if (reason == FallReason::None) {
            m_unsafeSeconds = 0.0f;
            return FallReason::None;
        }
        m_unsafeSeconds += deltaSeconds;
        if (m_unsafeSeconds < kFallHoldSeconds) return FallReason::None;
        m_fired = true;
        return reason;
    }

    // 重生完成：进入豁免期（存档坐标由调用方沿用既有逻辑搬运，本类不存坐标）
    void OnRespawned() {
        m_graceSeconds = kFallGraceSeconds;
        m_unsafeSeconds = 0.0f;
        m_wet = false;
        m_fired = false;
    }

    bool Armed() const { return !m_fired && m_graceSeconds <= 0.0f; }
    bool Wet() const { return m_wet; }
    float UnsafeSeconds() const { return m_unsafeSeconds; }

private:
    float m_unsafeSeconds = 0.0f;
    float m_graceSeconds = 0.0f;
    bool m_wet = false;
    bool m_fired = false;
};

// 存档点 → 站位（R 键与落水重生共用；只读/回写 InteractableSystem 的同一份存档坐标）
//   · 灯已点亮：灯位权威（saveX/Z = 灯位）；站位朝岛心偏 kLanternStandOffset 避让灯体
//   · 否则：fallback（GameSession::m_saveX/Z）权威并回写 SetSavePoint
struct SaveStandPos {
    float standX = 0.0f, standZ = 0.0f;   // 实际落点
    float saveX = 0.0f, saveZ = 0.0f;     // 权威存档坐标
    bool fromLantern = false;
};

inline SaveStandPos ResolveSaveStandPos(InteractableSystem& sys, float fallbackX, float fallbackZ, float centerX,
                                        float centerZ) {
    SaveStandPos out{};
    out.saveX = fallbackX;
    out.saveZ = fallbackZ;
    float lx = 0.0f, lz = 0.0f;
    if (sys.LastSavePoint(lx, lz)) {
        out.saveX = lx;
        out.saveZ = lz;
    } else {
        sys.SetSavePoint(out.saveX, out.saveZ);   // 出生点权威：写回交互系统，保持只有一份坐标
    }
    for (std::size_t i = 0; i < sys.Count(); ++i) {
        const InteractableDesc& d = sys.Desc(static_cast<uint16_t>(i));
        if (d.kind != InteractKind::Light) continue;
        if (std::fabs(d.x - out.saveX) < 0.5f && std::fabs(d.z - out.saveZ) < 0.5f) {
            out.fromLantern = true;
            break;
        }
    }
    out.standX = out.saveX;
    out.standZ = out.saveZ;
    if (out.fromLantern) {
        const float dx = centerX - out.saveX;
        const float dz = centerZ - out.saveZ;
        const float len = std::sqrt(dx * dx + dz * dz);
        if (len > 1e-3f) {
            out.standX += dx / len * kLanternStandOffset;
            out.standZ += dz / len * kLanternStandOffset;
        }
    }
    return out;
}

}  // namespace si
