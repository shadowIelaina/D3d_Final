#pragma once
// 可交互物与事件（路线 B / B-06）：
//   · 三种交互物：石灯 LIGHT（点燃=存档点）、可击碎岩石 BREAK、可推动石块 PUSH
//   · 状态机 Locked → Available → Done（Done 不重复触发）
//   · NearestInteractable(pos) 返回最近的可交互物（距离 < kInteractRadius 时 A 输出 promptKey）
//   · WorldEvent 队列：交互状态变化 / 登顶 / 发现 / 收集 / 存档，A 分发、C 上屏
// 纯 CPU 数据，不碰渲染；由 WorldRuntime 持有并喂给 A。
#include <cstdint>
#include <string>
#include <vector>

#include "gameplay/GameContract.h"

namespace si {

// 交互物类型（对应 promptKey）
enum class InteractKind : uint8_t {
    None = 0,
    Light,     // 石灯：点燃 + 存档
    Break,     // 可击碎岩石：击碎开路
    Push,      // 可推动石块：推到凹槽
};

// 交互物状态
enum class InteractState : uint8_t {
    Locked = 0,     // 前置未完成，不可交互
    Available,      // 可交互
    Done,           // 已完成（不重复触发）
};

const char* InteractKindToPrompt(InteractKind k);   // "LIGHT"/"BREAK"/"PUSH"

struct InteractableDesc {
    std::string id;                  // "1_lantern_01"
    InteractKind kind = InteractKind::None;
    float x = 0.0f, z = 0.0f;        // 世界坐标（XZ 平面）
    float interactRadius = kInteractRadius;   // 可交互半径（米）
    std::string requiresId;          // 前置交互物 id（空=无前置）
    bool isSavePoint = false;        // 石灯点燃时 = 存档点
};

class InteractableSystem {
public:
    void Clear();
    void Add(const InteractableDesc& desc);

    // 按 id 找（返回 -1 表示没找到）
    int FindById(const std::string& id) const;

    // 最近可交互物（pos 距离 < interactRadius 且状态 Available）；返回索引或 -1
    int NearestAvailable(float x, float z) const;

    // 玩家按 E 交互：对 idx 执行（Available→Done，触发对应事件）；返回是否真的交互了
    bool Trigger(uint16_t idx, const PlayerPose& player);

    // 事件队列：A 每帧取走并清空
    const std::vector<WorldEvent>& Events() const { return m_events; }
    void DrainEvents(std::vector<WorldEvent>& out);   // 把 m_events 追加到 out，再清空 m_events

    // 状态查询
    InteractState State(uint16_t idx) const;
    const InteractableDesc& Desc(uint16_t idx) const { return m_items[idx]; }
    size_t Count() const { return m_items.size(); }

    // 登顶判定：玩家进入山顶半径 + 所有"必经交互"已 Done
    // requiredIds 由关卡数据指定（空 = 只看位置）；summitPos/summitRadius 来自 IslandDesc
    bool CheckSummit(const PlayerPose& player, float summitX, float summitZ, float summitRadius,
                     const std::vector<std::string>& requiredIds);

    // 存档点：当前最近激活石灯位置（供 A 的 R 键回退用）；无则返回 false
    bool LastSavePoint(float& outX, float& outZ) const;

    void LogSummary() const;

private:
    std::vector<InteractableDesc> m_items;
    std::vector<InteractState> m_states;
    std::vector<WorldEvent> m_events;
    bool m_summitReached = false;
    float m_saveX = 0.0f, m_saveZ = 0.0f;
    bool m_hasSave = false;

    void PushEvent(EventType type, uint16_t id, float x, float y, float z, float param = 0.0f);
};

}  // namespace si
