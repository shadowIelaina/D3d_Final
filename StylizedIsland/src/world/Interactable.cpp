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
    m_events.clear();
    m_summitReached = false;
    m_hasSave = false;
}

void InteractableSystem::Add(const InteractableDesc& desc) {
    m_items.push_back(desc);
    // 有前置的初始 Locked，否则 Available
    m_states.push_back(desc.requiresId.empty() ? InteractState::Available : InteractState::Locked);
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
        const float dx = m_items[i].x - x;
        const float dz = m_items[i].z - z;
        const float d = std::sqrt(dx * dx + dz * dz);
        if (d < m_items[i].interactRadius && d < bestDist) {
            bestDist = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

bool InteractableSystem::Trigger(uint16_t idx, const PlayerPose& player) {
    if (idx >= m_items.size()) return false;
    if (m_states[idx] != InteractState::Available) return false;

    const InteractableDesc& item = m_items[idx];
    m_states[idx] = InteractState::Done;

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
    PushEvent(EventType::InteractableChanged, idx, item.x, 0.0f, item.z, changedParam);

    // 解锁后续前置（解锁通知走通用 InteractableChanged param=3）
    for (size_t i = 0; i < m_items.size(); ++i) {
        if (m_states[i] == InteractState::Locked && m_items[i].requiresId == item.id) {
            m_states[i] = InteractState::Available;
            PushEvent(EventType::InteractableChanged, static_cast<uint16_t>(i), m_items[i].x, 0.0f, m_items[i].z, 3.0f);
            LogInfo("交互物 %s 已解锁（前置 %s 完成）", m_items[i].id.c_str(), item.id.c_str());
        }
    }
    return true;
}

void InteractableSystem::DrainEvents(std::vector<WorldEvent>& out) {
    out.insert(out.end(), m_events.begin(), m_events.end());
    m_events.clear();
}

InteractState InteractableSystem::State(uint16_t idx) const {
    if (idx >= m_states.size()) return InteractState::Locked;
    return m_states[idx];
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

void InteractableSystem::PushEvent(EventType type, uint16_t id, float x, float y, float z, float param) {
    WorldEvent e;
    e.type = type;
    e.islandId = 1;   // B-07 多岛前固定岛 1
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
    }
}

}  // namespace si
