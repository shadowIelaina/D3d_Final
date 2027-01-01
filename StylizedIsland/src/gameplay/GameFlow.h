#pragma once
// ─────────────────────────────────────────────────────────────
// GameFlow — P2 V-12 / 环岛全环：第一关流程状态机（纯逻辑 / 不碰 GPU / 可 --flow-sim 离线跑通）
//
// 阶段（环岛「朝圣大回环」版本）：
//   Intro → Gates → ToSummit → Cleared → Epilogue
// 触发条件（全部由世界状态驱动，阶段只前进不后退）：
//   · Intro     ：开场（V-14 运镜/跳过键的接入点）。停留 kFlowIntroSeconds 后进入 Gates
//   · Gates     ：顺序门链——按 [route] flow 的交互物 id 顺序逐个推进：当前门的交互物 Done → 下一门；
//                 全部门 Done → ToSummit。缺 [route] flow 时退回旧行为：按 kind 分批
//                 （全部 Light → 全部 Break → 全部 Push），保证老数据/老测试仍能跑通
//   · ToSummit  ：山顶半径 + summit_requires 全部完成（由 InteractableSystem::CheckSummit 判定后传入
//                 summitReached）→ Cleared
//   · Cleared   ：登顶结算（V-15 的接入点）；上船（onBoat）后 → Epilogue「乘船离岛」
//   · Epilogue  ：终态（第一关流程收尾）
// 数据里缺某类交互物 / 门链为空时对应阶段自动跳过（不卡流程）。
// 契约：不新增 GameContract 字段——目标点走既有 NavState.objectiveX/Z，阶段变化发既有
//       EventType::ObjectiveChanged（param = 新阶段下标，仅日志/自检用）。
// ─────────────────────────────────────────────────────────────

#include <cstdint>
#include <string>
#include <vector>

#include "gameplay/GameContract.h"
#include "world/Interactable.h"

namespace si {

class WorldRuntime;

enum class FlowStage : uint8_t {
    Intro = 0,   // 开场（字幕/运镜）
    Gates,       // 环岛门链：当前目标 = 门链里下一个未完成的交互物
    ToSummit,    // 登上山顶鸟居
    Cleared,     // 第一关通关（结算）
    Epilogue,    // 乘船离岛
};

inline constexpr uint32_t kFlowStageCount = 5;

// 开场停留时长（秒）：V-14 的 3 s 运镜 / 任意键跳过接进来后，由它来缩短/跳过这一段
// （V-14 的运镜进度、淡入与字幕都读 StageSeconds()/IntroProgress()，与这里的时长同源）
inline constexpr float kFlowIntroSeconds = 3.0f;

const char* FlowStageName(FlowStage stage);   // 英文大写 ASCII（日志 / --flow-sim 用）

class GameFlow {
public:
    // 绑定世界数据：交互系统（门链/石灯/岩石/石块状态）+ 山顶（ToSummit 目标与判定半径）+ 码头（Epilogue 目标）
    // gateIds == nullptr 或为空：退回旧行为（按 kind 分批：Light → Break → Push）
    // sys == nullptr（未加载岛）时停在 Intro，目标点退化到 (0,0)
    void Init(const InteractableSystem* sys, float summitX, float summitZ, float summitRadius, float dockX,
              float dockZ, const std::vector<std::string>* gateIds = nullptr);

    // 每帧推进；返回 true = 本帧阶段或当前门发生变化。
    // 玩家位姿不在参数里：位姿判定的结果由 CheckSummit（山顶半径 + 前置）折算成 summitReached 传入。
    bool Update(float deltaSeconds, bool summitReached, bool onBoat);

    // P2 V-19：关卡重开——流程回到开场（Intro），用时/阶段计时归零、待发事件丢弃、门链回到第一门。
    //   交互物 / 收集 / 海图 / 存档点 / 角色与船的复位由 GameSession::RestartLevel 一并完成。
    void Reset();

    // P2 V-17 可选 save.ini：读档时把阶段与用时直接落到存档那一刻。
    //   不发 ObjectiveChanged（读档不刷横幅），阶段计时从 0 起算；门链进度按交互物实际状态重算
    //   （存档只记阶段，不单独记门序号）。后续推进仍由 Update 按世界状态判定。
    void RestoreSnapshot(FlowStage stage, float elapsed);

    // 阶段变化 / 门推进事件（ObjectiveChanged，param = 当前阶段下标），A 取走转给叠层/音频
    void DrainEvents(std::vector<WorldEvent>& out);

    FlowStage Stage() const { return m_stage; }
    const char* StageName() const { return FlowStageName(m_stage); }
    bool Inited() const { return m_inited; }
    bool Cleared() const { return m_stage == FlowStage::Cleared || m_stage == FlowStage::Epilogue; }

    // 环岛门链：当前门（Gates 阶段下一个未完成的交互物）
    const std::string& CurrentGateId() const;   // 非 Gates 阶段或门链走完 = 空串
    InteractKind GateKind() const;              // 当前门交互类型（Renderer 文案/光柱色用；无当前门 = Light）
    int GateIndex() const { return m_gateIndex; }   // 当前门序号（0 基）
    int GateCount() const { return static_cast<int>(m_gates.size()); }
    float GateProgress01() const;               // 门链推进度 0..1（ToSummit 之后 = 1）

    // 当前阶段目标点（罗盘菱形 / 屏外箭头 / 海图目标共用同一个点）
    void Objective(float& outX, float& outZ) const;

    float Elapsed() const { return m_elapsed; }            // 开场到登顶的用时（秒，Cleared 后冻结；V-15 结算用）
    float StageSeconds() const { return m_stageSeconds; }  // 当前阶段已停留秒数

    // P2 V-14：开场是否仍在进行 + 运镜进度（0→1）；任意键跳过时调用 SkipIntro()
    bool IntroActive() const { return m_stage == FlowStage::Intro; }
    float IntroProgress() const {
        if (m_stage != FlowStage::Intro) return 1.0f;
        const float t = m_stageSeconds / kFlowIntroSeconds;
        return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    }
    // 任意键跳过开场：把开场计时补满，下一次 Update 直接进入 Gates（后续阶段判定不受影响）
    void SkipIntro();

private:
    FlowStage m_stage = FlowStage::Intro;
    bool m_inited = false;
    uint8_t m_islandId = 1;
    const InteractableSystem* m_sys = nullptr;
    float m_summitX = 0.0f, m_summitZ = 0.0f, m_summitRadius = 8.0f;
    float m_dockX = 0.0f, m_dockZ = 0.0f;
    float m_elapsed = 0.0f;
    float m_stageSeconds = 0.0f;
    std::vector<uint16_t> m_gates;   // 门链：交互物下标（按推进顺序）
    int m_gateIndex = 0;
    std::vector<WorldEvent> m_events;

    void Enter(FlowStage next);
    void SyncGateIndex();            // 跳过已完成的门（读档恢复 / 进入 Gates 时用）
    int CurrentGateIdx() const;      // 当前门下标本（Gates 阶段且未走完），否则 -1
    bool GateDone(int gateIdx) const;
    void PushObjectiveEvent();       // 发 ObjectiveChanged（param = 当前阶段下标，目标点 = Objective()）
};

// --flow-sim：无窗口模拟走完整条主线（门链 → 登顶 → 乘船离岛），
// 逐步校验「阶段 / 门链顺序 / 目标点 / 交互可达 / 最终 Cleared 与 Epilogue」；返回全程是否 PASS
bool RunFlowSim(const WorldRuntime& world);

}  // namespace si
