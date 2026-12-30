#include "world/Interactable.h"

#include <algorithm>
#include <cmath>

#include "core/Log.h"

namespace si {

const char* InteractKindToPrompt(InteractKind k) {
    switch (k) {
        case InteractKind::Light: return "LIGHT";
        case InteractKind::Break: return "BREAK";
        case InteractKind::Push: return "PUSH";
        default: return nullptr;
    }
}

void InteractableSystem::Clear() {
    m_items.clear();
    m_states.clear();
    m_pushDist.clear();
    m_pushVis.clear();
    m_pushFrom.clear();
    m_pushSegEnd.clear();
    m_pushAnimT.clear();
    m_pushAnim.clear();
    m_events.clear();
    m_summitReached = false;
    m_hasSave = false;
}

void InteractableSystem::Add(const InteractableDesc& desc) {
    m_items.push_back(desc);
    // 有前置的初始 Locked，否则 Available
    m_states.push_back(desc.requiresId.empty() ? InteractState::Available : InteractState::Locked);
    m_pushDist.push_back(0.0f);
    m_pushVis.push_back(0.0f);
    m_pushFrom.push_back(0.0f);
    m_pushSegEnd.push_back(0.0f);
    m_pushAnimT.push_back(0.0f);
    m_pushAnim.push_back(0);
}

// P2 V-19：关卡重开——交互物状态机 / 推块行程 / 登顶标记 / 存档点全部回到「刚建岛」的初始值。
//   依赖的 Desc（坐标、槽位、前置）不动；未完成的缓动直接丢弃，石块视觉位置回起点。
void InteractableSystem::Reset() {
    for (size_t i = 0; i < m_items.size(); ++i) {
        m_states[i] = m_items[i].requiresId.empty() ? InteractState::Available : InteractState::Locked;
        m_pushDist[i] = 0.0f;
        m_pushVis[i] = 0.0f;
        m_pushFrom[i] = 0.0f;
        m_pushSegEnd[i] = 0.0f;
        m_pushAnimT[i] = 0.0f;
        m_pushAnim[i] = 0;
    }
    m_events.clear();
    m_summitReached = false;
    m_saveX = 0.0f;
    m_saveZ = 0.0f;
    m_hasSave = false;
}

void InteractableSystem::SetIslandId(uint32_t islandId) {
    // WorldEvent.islandId 是 uint8_t（契约冻结），越界钳到 255
    m_islandId = static_cast<uint8_t>(islandId > 255u ? 255u : islandId);
}

int InteractableSystem::FindById(const std::string& id) const {
    for (size_t i = 0; i < m_items.size(); ++i) {
        if (m_items[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

int InteractableSystem::NearestAvailable(float x, float z) const {
    int best = -1;
    float bestDist = 1e9f;
    for (size_t i = 0; i < m_items.size(); ++i) {
        if (m_states[i] != InteractState::Available) continue;
        // B-10：推块用当前推动位置（石块每档都在移动），其余用 ini 坐标
        float px = m_items[i].x, pz = m_items[i].z;
        if (m_items[i].kind == InteractKind::Push) PushWorldPos(static_cast<uint16_t>(i), px, pz);
        const float dx = px - x;
        const float dz = pz - z;
        const float d = std::sqrt(dx * dx + dz * dz);
        if (d < m_items[i].interactRadius && d < bestDist) {
            bestDist = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// B-10：起点→槽位总距离（无槽位 / 退化数据 = 0）
float InteractableSystem::PushTotalDist(uint16_t idx) const {
    if (idx >= m_items.size()) return 0.0f;
    const InteractableDesc& d = m_items[idx];
    if (!d.hasTarget) return 0.0f;
    const float dx = d.targetX - d.x;
    const float dz = d.targetZ - d.z;
    return std::sqrt(dx * dx + dz * dz);
}

float InteractableSystem::PushProgress(uint16_t idx) const {
    if (idx >= m_pushDist.size()) return 0.0f;
    return m_pushDist[idx];
}

int InteractableSystem::PushStepsLeft(uint16_t idx) const {
    const float total = PushTotalDist(idx);
    if (total <= 0.0f) return 0;
    const float left = total - PushProgress(idx);
    if (left <= 0.01f) return 0;
    const float step = std::max(0.1f, m_items[idx].pushStep);
    return static_cast<int>(std::ceil(left / step - 1e-4f));
}

bool InteractableSystem::PushWorldPos(uint16_t idx, float& outX, float& outZ) const {
    if (idx >= m_items.size()) return false;
    const InteractableDesc& d = m_items[idx];
    if (!d.hasTarget) return false;
    const float total = PushTotalDist(idx);
    // B-10 收尾：用视觉进度（缓动中的当前渲染位置）；落地那帧与逻辑进度精确相等，槽位不会漂
    float dist = PushProgress(idx);
    if (idx < m_pushVis.size()) dist = m_pushVis[idx];
    float t = 1.0f;
    if (total > 1e-3f) t = std::min(1.0f, dist / total);
    outX = d.x + (d.targetX - d.x) * t;
    outZ = d.z + (d.targetZ - d.z) * t;
    return true;
}

bool InteractableSystem::PushAnimating(uint16_t idx) const {
    if (idx >= m_pushAnim.size()) return false;
    return m_pushAnim[idx] != 0;
}

void InteractableSystem::Update(float deltaSeconds) {
    if (deltaSeconds <= 0.0f) return;
    for (size_t i = 0; i < m_items.size(); ++i) {
        if (m_pushAnim[i] == 0) continue;
        const uint16_t idx = static_cast<uint16_t>(i);
        const InteractableDesc& d = m_items[i];
        const float step = std::max(0.1f, d.pushStep);
        const float total = PushTotalDist(idx);
        float remain = deltaSeconds;
        // 本帧可能跨越多个排队档（连按 E 时），逐档落地；每档落地补一次音效点
        while (m_pushAnim[i] != 0 && remain > 1e-6f) {
            const float segLen = m_pushSegEnd[i] - m_pushFrom[i];
            const float t = std::min(kPushEaseDuration - m_pushAnimT[i], remain);
            m_pushAnimT[i] += t;
            remain -= t;
            const float k = (kPushEaseDuration > 1e-4f) ? std::min(1.0f, m_pushAnimT[i] / kPushEaseDuration) : 1.0f;
            const float e = k * k * (3.0f - 2.0f * k);   // smoothstep：起步/收尾都平滑
            m_pushVis[i] = m_pushFrom[i] + segLen * e;
            if (m_pushAnimT[i] < kPushEaseDuration - 1e-5f) break;   // 这一档还没走完，下帧继续

            // 本档落地：位置直接取档位终点（不靠插值累积误差，槽位落点保持精确）
            m_pushVis[i] = m_pushSegEnd[i];
            m_pushFrom[i] = m_pushSegEnd[i];
            m_pushAnimT[i] = 0.0f;
            const bool atSlot = (total - m_pushVis[i]) <= 0.01f;
            if (!atSlot) {
                // 每档到位补一个音效点（C 的 BlockPushed；横幅同文案 3 s 去重，不会刷屏）
                float px = d.x, pz = d.z;
                PushWorldPos(idx, px, pz);
                PushEvent(EventType::InteractableChanged, idx, px, 0.0f, pz, 2.0f);
                // 「还差几档」按视觉位置算（连按排队时 PushStepsLeft 是逻辑进度，会提前显示 0）
                const int left = static_cast<int>(std::ceil(std::max(0.0f, total - m_pushVis[i]) / step - 1e-4f));
                LogInfo("推块 %s 到位 %.2f / %.2f m（还差 %d 档）", d.id.c_str(), m_pushVis[i], total, left);
            }
            if (m_pushVis[i] < m_pushDist[i] - 1e-4f) {
                // 还有排队的档：接上下一段，用本帧剩余时间继续（连按 E 不跳档、不丢档）
                m_pushSegEnd[i] = std::min(m_pushDist[i], m_pushVis[i] + step);
                continue;
            }
            m_pushAnim[i] = 0;
            if (atSlot && m_states[i] == InteractState::Available) {
                LogInfo("推块 %s 已进入槽位 (%.1f, %.1f)", d.id.c_str(), d.targetX, d.targetZ);
                CompleteInteraction(idx);   // Done 流程（内含这一档的 InteractableChanged param=2）
            }
            break;
        }
    }
}

bool InteractableSystem::Trigger(uint16_t idx, const PlayerPose& player) {
    if (idx >= m_items.size()) return false;
    if (m_states[idx] != InteractState::Available) return false;

    const InteractableDesc& item = m_items[idx];

    // B-10：带槽位的石块分档推进——每按一次 E 前进 pushStep 米，抵达槽位才转 Done。
    //   B-10 收尾：推进只写逻辑进度 m_pushDist 并起一段 0.3 s 缓动；缓动期间再按 E 继续排队，
    //   视觉位置由 Update 连续插值（不跳档），每档落地时才补 InteractableChanged(param=2) 音效点；
    //   最后一档落地后由 Update 走 Done 流程：解锁后续前置 + ObjectiveChanged，summit_requires 因此才满足。
    if (item.kind == InteractKind::Push && item.hasTarget) {
        const float total = PushTotalDist(idx);
        const float step = std::max(0.1f, item.pushStep);
        const float before = m_pushDist[idx];
        if (total - before <= 0.01f) return false;   // 已推到槽位（等最后一档缓动落地）
        const float after = std::min(total, before + step);
        m_pushDist[idx] = after;
        if (m_pushAnim[idx] == 0) {
            // 起一段缓动：起点 = 当前视觉位置（已在缓动中则保持原段，新档排在它后面）
            m_pushAnim[idx] = 1;
            m_pushFrom[idx] = m_pushVis[idx];
            m_pushSegEnd[idx] = std::min(after, m_pushFrom[idx] + step);
            m_pushAnimT[idx] = 0.0f;
        }
        LogInfo("推块 %s 推进 %.2f → %.2f / %.2f m（还差 %d 档，缓动 %.2f s/档）", item.id.c_str(), before, after,
                total, PushStepsLeft(idx), kPushEaseDuration);
        return true;
    }

    CompleteInteraction(idx);
    return true;
}

void InteractableSystem::CompleteInteraction(uint16_t idx) {
    const InteractableDesc& item = m_items[idx];
    m_states[idx] = InteractState::Done;

    // 事件坐标：推块到位时用槽位位置（石块已在那里），其余用 ini 坐标
    float evX = item.x, evZ = item.z;
    if (item.kind == InteractKind::Push && item.hasTarget) PushWorldPos(idx, evX, evZ);

    // 触发对应事件（P1 V-09：Break/Push 不再发 Collected——Collected 只留给真实收集物；
    //   InteractableChanged 的 param 约定与 C 的横幅映射一致：0=石灯 / 1=岩石 / 2=石块 / 3=解锁/其他）
    float changedParam = 3.0f;
    switch (item.kind) {
        case InteractKind::Light:
            PushEvent(EventType::SavePoint, idx, item.x, 0.0f, item.z, 0.0f);
            if (item.isSavePoint) {
                m_saveX = item.x;
                m_saveZ = item.z;
                m_hasSave = true;
            }
            changedParam = 0.0f;
            break;
        case InteractKind::Break:
            changedParam = 1.0f;
            break;
        case InteractKind::Push:
            changedParam = 2.0f;
            break;
        default:
            break;
    }
    PushEvent(EventType::InteractableChanged, idx, evX, 0.0f, evZ, changedParam);

    // 解锁后续前置（解锁通知走通用 InteractableChanged param=3）
    for (size_t i = 0; i < m_items.size(); ++i) {
        if (m_states[i] == InteractState::Locked && m_items[i].requiresId == item.id) {
            m_states[i] = InteractState::Available;
            PushEvent(EventType::InteractableChanged, static_cast<uint16_t>(i), m_items[i].x, 0.0f, m_items[i].z, 3.0f);
            LogInfo("交互物 %s 已解锁（前置 %s 完成）", m_items[i].id.c_str(), item.id.c_str());
        }
    }

    // B-12：交互完成后「最近可交互目标」必然换人，补一次 ObjectiveChanged（A 分发横幅/音效，
    //   param = 当前仍可交互的数量，仅用于日志与后续 GameFlow 判阶段，C 只按事件类型上屏）
    uint32_t remaining = 0;
    for (InteractState st : m_states) {
        if (st == InteractState::Available) ++remaining;
    }
    PushEvent(EventType::ObjectiveChanged, idx, evX, 0.0f, evZ, static_cast<float>(remaining));
}

void InteractableSystem::DrainEvents(std::vector<WorldEvent>& out) {
    out.insert(out.end(), m_events.begin(), m_events.end());
    m_events.clear();
}

InteractState InteractableSystem::State(uint16_t idx) const {
    if (idx >= m_states.size()) return InteractState::Locked;
    return m_states[idx];
}

// P2 V-17 可选 save.ini：读档恢复单个交互物的状态与推块行程（无事件、无缓动、不重走前置链）
void InteractableSystem::RestoreState(uint16_t idx, InteractState state, float pushDist) {
    if (idx >= m_items.size() || idx >= m_states.size()) return;
    m_states[idx] = state;

    if (m_items[idx].kind != InteractKind::Push) return;
    const float total = PushTotalDist(idx);
    float dist = 0.0f;
    if (total > 0.0f) {
        dist = std::clamp(pushDist, 0.0f, total);
        if (dist >= total - 1e-3f) {
            dist = total;
            m_states[idx] = InteractState::Done;   // 已到槽位 → 状态必须是 Done
        }
    } else {
        // 无槽位的推块：行程只是观感，按档位截断即可
        dist = std::max(pushDist, 0.0f);
    }
    m_pushDist[idx] = dist;
    m_pushVis[idx] = dist;      // 视觉进度直接对齐，不做缓动
    m_pushFrom[idx] = dist;
    m_pushSegEnd[idx] = dist;
    m_pushAnimT[idx] = 0.0f;
    m_pushAnim[idx] = 0;
}

bool InteractableSystem::CheckSummit(const PlayerPose& player, float summitX, float summitZ,
                                     float summitRadius, const std::vector<std::string>& requiredIds) {
    if (m_summitReached) return false;   // 只触发一次

    // 位置判定
    const float dx = player.x - summitX;
    const float dz = player.z - summitZ;
    if (dx * dx + dz * dz > summitRadius * summitRadius) return false;

    // 必经交互完成判定
    for (const std::string& req : requiredIds) {
        const int idx = FindById(req);
        if (idx < 0) return false;   // 数据缺失，保守不触发
        if (m_states[idx] != InteractState::Done) return false;
    }

    m_summitReached = true;
    PushEvent(EventType::SummitReached, 0, summitX, player.y, summitZ, 1.0f);
    LogInfo("登顶判定通过：SummitReached 事件已分发");
    return true;
}

bool InteractableSystem::LastSavePoint(float& outX, float& outZ) const {
    if (!m_hasSave) return false;
    outX = m_saveX;
    outZ = m_saveZ;
    return true;
}

void InteractableSystem::SetSavePoint(float x, float z) {
    m_saveX = x;
    m_saveZ = z;
    m_hasSave = true;
}

void InteractableSystem::PushEvent(EventType type, uint16_t id, float x, float y, float z, float param) {
    WorldEvent e;
    e.type = type;
    e.islandId = m_islandId;   // B-12：由 WorldRuntime 注入的真实岛 id（旧版写死 1）
    e.id = id;
    e.x = x;
    e.y = y;
    e.z = z;
    e.param = param;
    m_events.push_back(e);
}

void InteractableSystem::LogSummary() const {
    LogInfo("交互物系统：%zu 个交互物", m_items.size());
    for (size_t i = 0; i < m_items.size(); ++i) {
        const char* st = (m_states[i] == InteractState::Available) ? "Available"
                        : (m_states[i] == InteractState::Done) ? "Done" : "Locked";
        LogInfo("  [%zu] %s (%s) @(%.1f, %.1f) r=%.1f  state=%s%s",
                i, m_items[i].id.c_str(), InteractKindToPrompt(m_items[i].kind),
                m_items[i].x, m_items[i].z, m_items[i].interactRadius, st,
                m_items[i].requiresId.empty() ? "" : " (前置)");
        // B-10：推块槽位与行程（到位后 Done 才满足 summit_requires）
        if (m_items[i].kind == InteractKind::Push && m_items[i].hasTarget) {
            const float total = PushTotalDist(static_cast<uint16_t>(i));
            const float step = std::max(0.1f, m_items[i].pushStep);
            LogInfo("       槽位 (%.1f, %.1f)  行程 %.2f m / 每档 %.2f m（共 %d 档，已推进 %.2f m，还差 %d 档）",
                    m_items[i].targetX, m_items[i].targetZ, total, step,
                    static_cast<int>(std::ceil(total / step - 1e-4f)),
                    PushProgress(static_cast<uint16_t>(i)), PushStepsLeft(static_cast<uint16_t>(i)));
        }
    }
}

}  // namespace si
