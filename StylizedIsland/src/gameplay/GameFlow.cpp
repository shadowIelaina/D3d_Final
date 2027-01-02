#include "gameplay/GameFlow.h"

#include <cmath>
#include <cstdio>
#include <string>

#include "core/Log.h"
#include "gameplay/FallRespawn.h"
#include "world/WorldRuntime.h"

namespace si {
namespace {

// --flow-sim：一档推块缓动的快进步长（0.3 s/档，给足 4 档的时间余量）
constexpr float kSimEaseFastForward = kPushEaseDuration * 4.0f;

const char* KindLabel(InteractKind kind) {
    switch (kind) {
        case InteractKind::Light: return "LIGHT";
        case InteractKind::Break: return "BREAK";
        case InteractKind::Push: return "PUSH";
        case InteractKind::Altar: return "ALTAR";
        default: return "?";
    }
}

}  // namespace

const char* FlowStageName(FlowStage stage) {
    switch (stage) {
        case FlowStage::Intro: return "INTRO";
        case FlowStage::Gates: return "GATES";
        case FlowStage::ToSummit: return "TO_SUMMIT";
        case FlowStage::Cleared: return "CLEARED";
        case FlowStage::Epilogue: return "EPILOGUE";
        default: return "?";
    }
}

void GameFlow::Init(const InteractableSystem* sys, float summitX, float summitZ, float summitRadius, float dockX,
                    float dockZ, const std::vector<std::string>* gateIds) {
    m_sys = sys;
    m_summitX = summitX;
    m_summitZ = summitZ;
    m_summitRadius = summitRadius;
    m_dockX = dockX;
    m_dockZ = dockZ;
    m_islandId = sys ? sys->IslandId() : 1;
    m_inited = (sys != nullptr);
    m_stage = FlowStage::Intro;
    m_stageSeconds = 0.0f;
    m_elapsed = 0.0f;
    m_events.clear();
    m_gates.clear();
    m_gateIndex = 0;

    // 门链：优先用 [route] flow 给的顺序（环岛全环）；缺省退回旧行为（Light → Break → Push 分批）
    if (m_sys) {
        if (gateIds && !gateIds->empty()) {
            for (const std::string& id : *gateIds) {
                int found = -1;
                for (size_t i = 0; i < m_sys->Count(); ++i) {
                    if (m_sys->Desc(static_cast<uint16_t>(i)).id == id) {
                        found = static_cast<int>(i);
                        break;
                    }
                }
                if (found < 0) {
                    LogWarn("[V-12] [route] flow 引用了不存在的交互物 '%s'，已跳过该门", id.c_str());
                    continue;
                }
                m_gates.push_back(static_cast<uint16_t>(found));
            }
        } else {
            for (InteractKind kind : {InteractKind::Light, InteractKind::Break, InteractKind::Push}) {
                for (size_t i = 0; i < m_sys->Count(); ++i) {
                    if (m_sys->Desc(static_cast<uint16_t>(i)).kind == kind) {
                        m_gates.push_back(static_cast<uint16_t>(i));
                    }
                }
            }
        }
    }

    LogInfo("[V-12] 流程状态机就绪：阶段 %s，门链 %d 门，山顶 (%.1f, %.1f) r=%.1f，码头 (%.1f, %.1f)%s",
            StageName(), static_cast<int>(m_gates.size()), summitX, summitZ, summitRadius, dockX, dockZ,
            m_inited ? "" : "（未加载岛：停在 INTRO）");
}

bool GameFlow::Update(float deltaSeconds, bool summitReached, bool onBoat) {
    const float dt = (deltaSeconds > 0.0f) ? deltaSeconds : 0.0f;
    m_stageSeconds += dt;
    // 通关用时：开场 → 登顶（Cleared 之后冻结，V-15 结算面板读它）
    if (m_stage != FlowStage::Cleared && m_stage != FlowStage::Epilogue) m_elapsed += dt;

    if (!m_inited) return false;   // 未加载岛：停在 INTRO，不推进

    const FlowStage before = m_stage;
    const int beforeGate = m_gateIndex;
    for (int guard = 0; guard < static_cast<int>(kFlowStageCount); ++guard) {
        FlowStage next = m_stage;
        switch (m_stage) {
            case FlowStage::Intro:
                if (m_stageSeconds >= kFlowIntroSeconds) {
                    next = m_gates.empty() ? FlowStage::ToSummit : FlowStage::Gates;
                }
                break;
            case FlowStage::Gates:
                SyncGateIndex();   // 当前门 Done → 下一门（可能连跳多个已完成的门）
                if (m_gateIndex >= static_cast<int>(m_gates.size())) next = FlowStage::ToSummit;
                break;
            case FlowStage::ToSummit:
                if (summitReached) next = FlowStage::Cleared;
                break;
            case FlowStage::Cleared:
                if (onBoat) next = FlowStage::Epilogue;
                break;
            case FlowStage::Epilogue:
                break;
        }
        if (next == m_stage) break;
        Enter(next);
    }

    const bool gateAdvanced = (m_stage == FlowStage::Gates && m_gateIndex != beforeGate);
    if (gateAdvanced) {
        // 门推进：目标点换到下一门 → 走既有 ObjectiveChanged 事件 + 日志
        PushObjectiveEvent();
        float ox = 0.0f, oz = 0.0f;
        Objective(ox, oz);
        LogInfo("[V-12] 流程门 → %d / %d：%s（目标点 %.1f, %.1f）", m_gateIndex + 1,
                static_cast<int>(m_gates.size()), CurrentGateId().c_str(), ox, oz);
    }
    return (m_stage != before) || gateAdvanced;
}

void GameFlow::SkipIntro() {
    if (m_stage != FlowStage::Intro) return;
    if (m_stageSeconds < kFlowIntroSeconds) {
        m_stageSeconds = kFlowIntroSeconds;   // 下一次 Update 即推进到 Gates
        LogInfo("[V-14] 开场运镜跳过（任意键）：直接落到正常游戏视角，后续阶段照常判定");
    }
}

// P2 V-19：关卡重开——状态机回到开场、用时归零、未分发的事件丢弃；交互物/收集由 WorldRuntime::ResetLevel 复位
void GameFlow::Reset() {
    m_stage = FlowStage::Intro;
    m_stageSeconds = 0.0f;
    m_elapsed = 0.0f;
    m_gateIndex = 0;
    m_events.clear();
    LogInfo("[V-19] 流程复位：回到 %s（用时清零，%s）", StageName(), m_inited ? "交互物与收集已复位" : "未加载岛");
}

void GameFlow::DrainEvents(std::vector<WorldEvent>& out) {
    out.insert(out.end(), m_events.begin(), m_events.end());
    m_events.clear();
}

const std::string& GameFlow::CurrentGateId() const {
    static const std::string kEmpty;
    if (m_stage != FlowStage::Gates) return kEmpty;
    const int idx = CurrentGateIdx();
    if (idx < 0) return kEmpty;
    return m_sys->Desc(static_cast<uint16_t>(idx)).id;
}

InteractKind GameFlow::GateKind() const {
    const int idx = (m_stage == FlowStage::Gates) ? CurrentGateIdx() : -1;
    if (idx < 0) return InteractKind::Light;
    return m_sys->Desc(static_cast<uint16_t>(idx)).kind;
}

float GameFlow::GateProgress01() const {
    const int n = static_cast<int>(m_gates.size());
    if (n <= 0) return (m_stage == FlowStage::Intro) ? 0.0f : 1.0f;
    if (m_stage == FlowStage::Intro) return 0.0f;
    if (m_stage == FlowStage::Gates) {
        const float t = static_cast<float>(m_gateIndex) / static_cast<float>(n);
        return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    }
    return 1.0f;
}

void GameFlow::Objective(float& outX, float& outZ) const {
    outX = 0.0f;
    outZ = 0.0f;
    switch (m_stage) {
        case FlowStage::Intro:
        case FlowStage::Gates: {
            const int idx = CurrentGateIdx();
            if (idx >= 0) {
                const InteractableDesc& d = m_sys->Desc(static_cast<uint16_t>(idx));
                outX = d.x;
                outZ = d.z;
                // 推块沿槽位一档档移动：目标点跟石块当前位置走，不指向 ini 起点
                if (d.kind == InteractKind::Push) m_sys->PushWorldPos(static_cast<uint16_t>(idx), outX, outZ);
            } else {
                outX = m_summitX;
                outZ = m_summitZ;
            }
            break;
        }
        case FlowStage::ToSummit:
        case FlowStage::Cleared:
            outX = m_summitX;
            outZ = m_summitZ;
            break;
        case FlowStage::Epilogue:
            outX = m_dockX;
            outZ = m_dockZ;
            break;
    }
}

void GameFlow::Enter(FlowStage next) {
    m_stage = next;
    m_stageSeconds = 0.0f;
    if (next == FlowStage::Gates) SyncGateIndex();
    PushObjectiveEvent();
    float ox = 0.0f, oz = 0.0f;
    Objective(ox, oz);
    LogInfo("[V-12] 流程阶段 → %s（目标点 %.1f, %.1f）", FlowStageName(next), ox, oz);
}

void GameFlow::SyncGateIndex() {
    if (!m_sys) return;
    while (m_gateIndex < static_cast<int>(m_gates.size()) && GateDone(m_gateIndex)) ++m_gateIndex;
}

int GameFlow::CurrentGateIdx() const {
    if (m_gateIndex < 0 || m_gateIndex >= static_cast<int>(m_gates.size())) return -1;
    return static_cast<int>(m_gates[m_gateIndex]);
}

bool GameFlow::GateDone(int gateIdx) const {
    if (!m_sys || gateIdx < 0 || gateIdx >= static_cast<int>(m_gates.size())) return true;
    return m_sys->State(m_gates[gateIdx]) == InteractState::Done;
}

void GameFlow::PushObjectiveEvent() {
    float ox = 0.0f, oz = 0.0f;
    Objective(ox, oz);
    // 契约既有事件：ObjectiveChanged（param = 当前阶段下标，C 只按类型上屏「目标已更新」）
    WorldEvent e{};
    e.type = EventType::ObjectiveChanged;
    e.islandId = m_islandId;
    e.id = 0;
    e.x = ox;
    e.y = 0.0f;
    e.z = oz;
    e.param = static_cast<float>(static_cast<uint32_t>(m_stage));
    m_events.push_back(e);
}

// ─────────────────────────────────────────────────────────────
// --flow-sim：离线全链模拟（无窗口 / 无 GPU）
// ─────────────────────────────────────────────────────────────
bool RunFlowSim(const WorldRuntime& world) {
    LogInfo("── --flow-sim（环岛门链版：GameFlow 五阶段离线全链，无需窗口）──");
    if (!world.IslandLoaded()) {
        LogError("  --flow-sim 失败：岛数据未加载");
        return false;
    }
    const IslandDesc& d = world.Desc();

    // 拷贝一份运行时：交互状态在模拟里推进，不影响调用方（与 --verify-route 同一手法）
    WorldRuntime sim = world;
    InteractableSystem& sys = sim.Interactables();

    // 期望门链：与 GameFlow::Init 同源（[route] flow；缺省按 kind 分批 Light → Break → Push）
    std::vector<std::string> gateIds = d.flowOrder;
    if (gateIds.empty()) {
        for (InteractKind kind : {InteractKind::Light, InteractKind::Break, InteractKind::Push}) {
            for (size_t i = 0; i < sys.Count(); ++i) {
                if (sys.Desc(static_cast<uint16_t>(i)).kind == kind) {
                    gateIds.push_back(sys.Desc(static_cast<uint16_t>(i)).id);
                }
            }
        }
    }
    const int gateCount = static_cast<int>(gateIds.size());

    auto GateIdx = [&](const std::string& id) -> int {
        for (size_t i = 0; i < sys.Count(); ++i) {
            if (sys.Desc(static_cast<uint16_t>(i)).id == id) return static_cast<int>(i);
        }
        return -1;
    };

    GameFlow flow;
    flow.Init(&sys, d.summit.x, d.summit.z, d.summitRadius, d.dock.x, d.dock.z, &d.flowOrder);

    bool pass = true;
    auto check = [&](bool cond, const std::string& what) {
        if (cond) {
            LogInfo("  PASS  %s", what.c_str());
        } else {
            LogError("  FAIL  %s", what.c_str());
            pass = false;
        }
    };
    auto match = [](float ax, float az, float bx, float bz) { return std::hypot(ax - bx, az - bz) < 0.6f; };

    PlayerPose pp{};
    pp.x = d.spawn.x;
    pp.z = d.spawn.z;
    pp.y = 0.0f;
    pp.onGround = true;
    const float dt = 1.0f / 60.0f;

    LogInfo("  --flow-sim：门链 %d 门（%s）", gateCount, d.flowOrder.empty() ? "旧数据按 kind 分批" : "[route] flow");

    // 1) 开场：INTRO → GATES，开场目标已指向第一门
    flow.Update(dt, false, false);
    check(flow.Stage() == FlowStage::Intro, "开场阶段 = INTRO");
    check(gateCount > 0 && flow.GateCount() == gateCount, "门链已载入（门数一致）");
    {
        float ox = 0.0f, oz = 0.0f;
        flow.Objective(ox, oz);
        const int g0 = gateCount > 0 ? GateIdx(gateIds[0]) : -1;
        const bool has = (g0 >= 0);
        const float lx = has ? sys.Desc(static_cast<uint16_t>(g0)).x : 0.0f;
        const float lz = has ? sys.Desc(static_cast<uint16_t>(g0)).z : 0.0f;
        check(has && match(ox, oz, lx, lz), "开场目标点已指向第一门（" + (has ? gateIds[0] : std::string("?")) + "）");
    }
    flow.Update(kFlowIntroSeconds + 0.1f, false, false);
    check(flow.Stage() == FlowStage::Gates, "开场结束 → GATES（门链开始）");

    // 2) 门链：逐门推进——目标点 = 当前门交互物 → 走到跟前按 E（推块连按到槽位）→ 下一门 → 全门完成进 TO_SUMMIT
    for (int gi = 0; gi < gateCount; ++gi) {
        char msg[192];
        const std::string& gid = gateIds[gi];
        const int idx = GateIdx(gid);
        if (idx < 0) {
            check(false, "门 " + gid + " 不在交互物表里");
            continue;
        }
        const InteractableDesc& item = sys.Desc(static_cast<uint16_t>(idx));
        std::snprintf(msg, sizeof(msg), "门 %d / %d = %s（%s）", gi + 1, gateCount, gid.c_str(), KindLabel(item.kind));
        check(flow.Stage() == FlowStage::Gates && flow.CurrentGateId() == gid && flow.GateIndex() == gi &&
                  flow.GateKind() == item.kind,
              std::string("当前门 ") + msg);

        float wx = 0.0f, wz = 0.0f;
        sim.InteractableWorldPos(static_cast<uint16_t>(idx), wx, wz);
        float ox = 0.0f, oz = 0.0f;
        flow.Objective(ox, oz);
        std::snprintf(msg, sizeof(msg), "门 %s 目标点 = 交互物当前位置 (%.1f, %.1f)", gid.c_str(), wx, wz);
        check(match(ox, oz, wx, wz), msg);

        // 走到交互物跟前按 E；推块每档 0.3 s 缓动，快进落地直到 Done
        pp.x = wx;
        pp.z = wz;
        int presses = 0;
        while (sys.State(static_cast<uint16_t>(idx)) != InteractState::Done && presses < 32) {
            ++presses;
            sys.Trigger(static_cast<uint16_t>(idx), pp);
            sys.Update(kSimEaseFastForward);
        }
        std::snprintf(msg, sizeof(msg), "门 %s 完成（按 E %d 次）", gid.c_str(), presses);
        check(sys.State(static_cast<uint16_t>(idx)) == InteractState::Done, msg);

        flow.Update(dt, false, false);
        if (gi + 1 < gateCount) {
            check(flow.Stage() == FlowStage::Gates && flow.CurrentGateId() == gateIds[gi + 1] &&
                      flow.GateIndex() == gi + 1,
                  std::string("门推进 → ") + gateIds[gi + 1]);
        } else {
            check(flow.Stage() == FlowStage::ToSummit, "全部门完成 → TO_SUMMIT");
        }
    }
    if (gateCount == 0) {
        check(false, "门链为空（数据里没有可推进的交互物）");
    }

    // 3) 登顶：目标点 = 山顶鸟居；CheckSummit 触发后阶段进 CLEARED
    check(flow.Stage() == FlowStage::ToSummit, "门链完成 → TO_SUMMIT");
    {
        float ox = 0.0f, oz = 0.0f;
        flow.Objective(ox, oz);
        check(match(ox, oz, d.summit.x, d.summit.z), "登顶阶段目标点 = 山顶鸟居");
    }
    // 批次9：登顶还要求收集物全部拾取——先模拟沿主线拾取 8/8，再进山顶判定
    for (size_t i = 0; i < sim.CollectibleCount(); ++i) {
        const CollectibleDesc& c = sim.Collectible(static_cast<uint16_t>(i));
        sim.TryCollect(c.pos.x, c.pos.z);
    }
    pp.x = d.summit.x;
    pp.z = d.summit.z;
    // 先验证「未收齐不结束」：没收齐时山顶判定必须不触发（把已收集数按 0 传入）
    check(!sys.CheckSummit(pp, d.summit.x, d.summit.z, d.summitRadius, d.summitRequires, 0,
                           static_cast<uint32_t>(sim.CollectibleCount())),
          "收集物未收齐时登顶判定不触发（不会提前结束）");
    // 批次33：山顶神祠装置——必须先与装置交互（E）才会结束游戏；未交互时站在山顶也不触发
    int altarIdx = -1;
    for (size_t i = 0; i < sys.Count(); ++i) {
        if (sys.Desc(static_cast<uint16_t>(i)).kind == InteractKind::Altar) {
            altarIdx = static_cast<int>(i);
            break;
        }
    }
    check(altarIdx >= 0, "山顶神祠装置存在（kind=altar）");
    if (altarIdx >= 0) {
        const uint16_t aidx = static_cast<uint16_t>(altarIdx);
        check(sys.State(aidx) == InteractState::Available, "五门完成后神祠装置解锁（Available）");
        check(!sys.CheckSummit(pp, d.summit.x, d.summit.z, d.summitRadius, d.summitRequires, sim.CollectedCount(),
                               static_cast<uint32_t>(sim.CollectibleCount())),
              "神祠装置未交互时登顶判定不触发（不会自动结束游戏）");
        pp.x = sys.Desc(aidx).x;
        pp.z = sys.Desc(aidx).z;
        const bool altarTriggered = sys.Trigger(aidx, pp);
        check(altarTriggered && sys.State(aidx) == InteractState::Done, "与神祠装置交互（E）→ 装置启动（Done）");
    }
    pp.x = d.summit.x;
    pp.z = d.summit.z;
    const bool summit = sys.CheckSummit(pp, d.summit.x, d.summit.z, d.summitRadius, d.summitRequires,
                                        sim.CollectedCount(), static_cast<uint32_t>(sim.CollectibleCount()));
    check(summit, "装置启动 + 门链/收集完成后登顶判定触发（SummitReached）");
    flow.Update(dt, true, false);
    check(flow.Stage() == FlowStage::Cleared && flow.Cleared(), "登顶 → CLEARED（第一关通关）");
    check(flow.Elapsed() > 0.0f, "通关用时已累计（V-15 结算读它）");

    // 4) 结算后乘船离岛 → EPILOGUE，目标点 = 码头
    flow.Update(dt, true, true);
    check(flow.Stage() == FlowStage::Epilogue, "上船 → EPILOGUE（乘船离岛）");
    {
        float ox = 0.0f, oz = 0.0f;
        flow.Objective(ox, oz);
        check(match(ox, oz, d.dock.x, d.dock.z), "离岛目标点 = 码头");
    }

    // 5) 阶段只前进：终态再更新若干帧不回退
    for (int i = 0; i < 30; ++i) flow.Update(dt, true, true);
    check(flow.Stage() == FlowStage::Epilogue, "终态稳定（30 帧不回退）");

    // 6) 阶段变化事件：门链每门一条（param = GATES）+ TO_SUMMIT + CLEARED + EPILOGUE = 门数 + 3
    auto CheckEvents = [&](const std::vector<WorldEvent>& evs, const char* tag) {
        uint32_t objEvents = 0;
        bool seqOk = true;
        const uint32_t expect = static_cast<uint32_t>(gateCount + 3);
        for (const WorldEvent& e : evs) {
            if (e.type != EventType::ObjectiveChanged) continue;
            ++objEvents;
            const uint32_t wantStage = (objEvents <= static_cast<uint32_t>(gateCount))
                                           ? static_cast<uint32_t>(FlowStage::Gates)
                                           : static_cast<uint32_t>(FlowStage::ToSummit) + (objEvents - static_cast<uint32_t>(gateCount) - 1);
            if (static_cast<uint32_t>(e.param + 0.5f) != wantStage) seqOk = false;
        }
        char msg[192];
        std::snprintf(msg, sizeof(msg), "%s：阶段/门事件 %u 条（GATES×%d → TO_SUMMIT → CLEARED → EPILOGUE）", tag,
                      objEvents, gateCount);
        check(objEvents == expect && seqOk, msg);
    };
    {
        std::vector<WorldEvent> events;
        flow.DrainEvents(events);
        CheckEvents(events, "首轮事件");
    }

    // ── 7) P2 V-19 重开：世界 + 流程复位，全部回到「刚建岛」状态 ──
    sim.RevealFog(d.spawn.x, d.spawn.z, 120.0f);
    sim.ResetLevel();
    flow.Reset();
    check(flow.Stage() == FlowStage::Intro && flow.IntroActive(), "重开 → 流程阶段回到开场（INTRO）");
    check(flow.Elapsed() == 0.0f && flow.StageSeconds() == 0.0f, "重开 → 通关用时 / 阶段计时清零");
    check(flow.GateIndex() == 0, "重开 → 门链回到第 1 门");
    check(sim.CollectedCount() == 0, "重开 → 收集计数清零（0 / 8）");
    check(!sys.SummitReached(), "重开 → 登顶标记清除（可再次触发）");
    {
        float sx = 0.0f, sz = 0.0f;
        check(!sys.LastSavePoint(sx, sz), "重开 → 石灯存档点复位（回到出生点存档）");
    }
    {
        bool statesOk = true;
        float pushMiss = 0.0f;
        for (size_t i = 0; i < sys.Count(); ++i) {
            const uint16_t idx = static_cast<uint16_t>(i);
            const InteractableDesc& item = sys.Desc(idx);
            const InteractState want =
                item.requiresId.empty() ? InteractState::Available : InteractState::Locked;
            if (sys.State(idx) != want) statesOk = false;
            if (item.kind == InteractKind::Push) {
                float px = 0.0f, pz = 0.0f;
                sim.InteractableWorldPos(idx, px, pz);
                const float miss = std::hypot(px - item.x, pz - item.z);
                if (miss > pushMiss) pushMiss = miss;
            }
        }
        check(statesOk, "重开 → 交互物（石灯×3/岩石/石块）状态回初始：无前置 Available / 有前置 Locked");
        check(pushMiss < 0.01f, "重开 → 石块位置回到初始点");
    }
    if (const IslandMapData* map = sim.Map()) {
        // 迷雾用 Baker 自己的掩码（拷贝运行时里 IslandMapData.fog 仍指向源对象，不能用来判重置）
        const std::vector<uint8_t>& fog = sim.Baker().FogMask();
        bool fogReset = true;
        for (uint8_t v : fog) {
            if (v != 0) {
                fogReset = false;
                break;
            }
        }
        bool pinsReset = true;
        for (uint32_t i = 0; i < map->landmarkCount; ++i) {
            if (map->landmarks[i].discovered != 0) pinsReset = false;
        }
        check(fogReset && pinsReset, "重开 → 海图迷雾 / 地标发现回初始");
    }

    // ── 8) 重开后再通关：完整重走一遍门链（全部门 → 登顶 → 上船），阶段链与事件复现 ──
    pp.x = d.spawn.x;
    pp.z = d.spawn.z;
    flow.Update(dt, false, false);
    flow.Update(kFlowIntroSeconds + 0.1f, false, false);
    check(flow.Stage() == FlowStage::Gates && flow.CurrentGateId() == gateIds[0],
          "重开后开场结束 → GATES（可完整重走）");
    for (int gi = 0; gi < gateCount; ++gi) {
        const int idx = GateIdx(gateIds[gi]);
        if (idx < 0) {
            check(false, "重开门 " + gateIds[gi] + " 不在交互物表里");
            continue;
        }
        pp.x = sys.Desc(static_cast<uint16_t>(idx)).x;
        pp.z = sys.Desc(static_cast<uint16_t>(idx)).z;
        int presses = 0;
        while (sys.State(static_cast<uint16_t>(idx)) != InteractState::Done && presses < 32) {
            ++presses;
            sys.Trigger(static_cast<uint16_t>(idx), pp);
            sys.Update(kSimEaseFastForward);
        }
        flow.Update(dt, false, false);
        if (gi + 1 < gateCount) {
            check(flow.Stage() == FlowStage::Gates && flow.CurrentGateId() == gateIds[gi + 1],
                  std::string("重开后门推进 → ") + gateIds[gi + 1]);
        } else {
            check(flow.Stage() == FlowStage::ToSummit, "重开后全部门完成 → TO_SUMMIT");
        }
    }
    for (size_t i = 0; i < sim.CollectibleCount(); ++i) {
        const CollectibleDesc& c = sim.Collectible(static_cast<uint16_t>(i));
        sim.TryCollect(c.pos.x, c.pos.z);
    }
    pp.x = d.summit.x;
    pp.z = d.summit.z;
    // 批次33：重开后同样必须重新与神祠装置交互
    int altarIdx2 = -1;
    for (size_t i = 0; i < sys.Count(); ++i) {
        if (sys.Desc(static_cast<uint16_t>(i)).kind == InteractKind::Altar) {
            altarIdx2 = static_cast<int>(i);
            break;
        }
    }
    if (altarIdx2 >= 0) {
        const uint16_t aidx = static_cast<uint16_t>(altarIdx2);
        check(sys.State(aidx) == InteractState::Available, "重开后神祠装置解锁（Available）");
        check(!sys.CheckSummit(pp, d.summit.x, d.summit.z, d.summitRadius, d.summitRequires, sim.CollectedCount(),
                               static_cast<uint32_t>(sim.CollectibleCount())),
              "重开后神祠装置未交互时登顶判定不触发");
        pp.x = sys.Desc(aidx).x;
        pp.z = sys.Desc(aidx).z;
        sys.Trigger(aidx, pp);
        pp.x = d.summit.x;
        pp.z = d.summit.z;
        check(sys.State(aidx) == InteractState::Done, "重开后与神祠装置交互 → 装置启动（Done）");
    }
    const bool summit2 = sys.CheckSummit(pp, d.summit.x, d.summit.z, d.summitRadius, d.summitRequires,
                                         sim.CollectedCount(), static_cast<uint32_t>(sim.CollectibleCount()));
    flow.Update(dt, true, false);
    check(summit2 && flow.Stage() == FlowStage::Cleared, "重开后登顶 → CLEARED（第二遍通关）");
    flow.Update(dt, true, true);
    check(flow.Stage() == FlowStage::Epilogue, "重开后上船 → EPILOGUE（第二遍离岛）");
    {
        std::vector<WorldEvent> events2;
        flow.DrainEvents(events2);
        CheckEvents(events2, "重开后事件复现");
    }
    for (size_t i = 0; i < sim.CollectibleCount(); ++i) {
        const CollectibleDesc& c = sim.Collectible(static_cast<uint16_t>(i));
        sim.TryCollect(c.pos.x, c.pos.z);
    }
    check(sim.CollectedCount() == sim.CollectibleCount(), "重开后可重新拾取全部收集物（8 / 8）");

    // ── 9) P2 V-17：落水 / 越界 / 掉出世界 → 回当前存档点（滞回判定 + 与 R 共用坐标） ──
    {
        FallGuard guard;
        bool shoreSpam = false;
        for (int i = 0; i < 180; ++i) {
            // 岸边水线来回：0.60 m ↔ 0.35 m，都在入水阈值 0.65 m 以下 → 永远不该触发
            const FallReason r = guard.Update(dt, (i % 2 == 0) ? 0.60f : 0.35f, false, false);
            if (r != FallReason::None) shoreSpam = true;
        }
        check(!shoreSpam, "V-17 滞回：岸边水深 0.35~0.60 m 反复波动不触发重生");

        FallReason hit = FallReason::None;
        int frames = 0;
        while (hit == FallReason::None && frames < 60) {
            ++frames;
            hit = guard.Update(dt, 1.10f, false, false);
        }
        char msg[192];
        std::snprintf(msg, sizeof(msg), "V-17 落水：持续深水 1.10 m 第 %d 帧触发 WATER（%.2f s）", frames,
                      static_cast<double>(frames) * dt);
        check(hit == FallReason::Water, msg);

        // 重生后豁免：即使仍在深水里也不重复触发（0.2 s < kFallGraceSeconds 0.8 s）
        guard.OnRespawned();
        bool reFired = false;
        for (int i = 0; i < 12; ++i) {
            if (guard.Update(dt, 1.30f, false, false) != FallReason::None) reFired = true;
        }
        check(!reFired, "V-17 豁免：重生后 0.8 s 内不重复触发");

        // 重生目标 = 当前存档点：与 R 共用 ResolveSaveStandPos（灯位权威 + 避让 1.4 m）
        float lx = 0.0f, lz = 0.0f;
        const bool hasSave = sys.LastSavePoint(lx, lz);
        const SaveStandPos stand = ResolveSaveStandPos(sys, d.spawn.x, d.spawn.z, d.center.x, d.center.z);
        const float off = std::hypot(stand.standX - stand.saveX, stand.standZ - stand.saveZ);
        check(hasSave && std::fabs(stand.saveX - lx) < 0.01f && std::fabs(stand.saveZ - lz) < 0.01f,
              "V-17 落水重生：回的是同一份石灯存档坐标（没有第二份存档状态）");
        check(stand.fromLantern && std::fabs(off - kLanternStandOffset) < 0.05f,
              "V-17 落水重生：站位 = 石灯存档点朝岛心避让 1.4 m（与 R 同源）");

        // 越界 / 掉出世界：同样要持续 0.35 s；Void 优先级高于 Bounds
        guard.Reset();
        FallReason bounds = FallReason::None;
        for (int i = 0; i < 40 && bounds == FallReason::None; ++i) {
            bounds = guard.Update(dt, -1.0f, true, false);
        }
        check(bounds == FallReason::Bounds, "V-17 越界：走出岛域边界 → BOUNDS");
        guard.Reset();
        FallReason voided = FallReason::None;
        int voidFrames = 0;
        while (voided == FallReason::None && voidFrames < 40) {
            ++voidFrames;
            voided = guard.Update(dt, 0.0f, true, true);
        }
        check(voided == FallReason::Void, "V-17 掉出世界：低于世界底面优先判 VOID（高于 BOUNDS）");
    }

    LogInfo("── --flow-sim 结果: %s（首轮 INTRO→GATES×%d→TO_SUMMIT→CLEARED→EPILOGUE，重开复位后二轮再通关）──",
            pass ? "PASS" : "FAIL", gateCount);
    return pass;
}

}  // namespace si
