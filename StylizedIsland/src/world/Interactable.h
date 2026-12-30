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

// B-10：推块每档推进距离（米）缺省值；ini [interact.xx] step 可覆盖
inline constexpr float kPushStepDefault = 1.6f;

// B-10 收尾：推块每档缓动时长（秒）——瞬时位移 1.6 m 手感突兀，改成 smoothstep 缓动
inline constexpr float kPushEaseDuration = 0.3f;

struct InteractableDesc {
    std::string id;                  // "1_lantern_01"
    InteractKind kind = InteractKind::None;
    float x = 0.0f, z = 0.0f;        // 世界坐标（XZ 平面）
    float interactRadius = kInteractRadius;   // 可交互半径（米）
    std::string requiresId;          // 前置交互物 id（空=无前置）
    bool isSavePoint = false;        // 石灯点燃时 = 存档点

    // B-10：推块槽位（仅 Push 有效）——石块沿「起点→槽位」推进，走到槽位才算 Done，
    //   summit_requires 引用它时才真正解锁登顶前置。无槽位时沿用旧行为（瞬时沿岛心推 1 档）。
    bool hasTarget = false;
    float targetX = 0.0f, targetZ = 0.0f;   // 凹槽世界坐标
    float pushStep = kPushStepDefault;      // 每按一次 E 推进的距离（米）
};

class InteractableSystem {
public:
    void Clear();
    void Add(const InteractableDesc& desc);

    // P2 V-19：关卡重开——所有交互物回到初始状态（无前置 = Available，有前置 = Locked）、
    //   推块行程/缓动归零、登顶标记与存档点清除、挂起事件丢弃。条目（Desc）保持不变。
    void Reset();

    // B-12：事件归属岛 id（WorldRuntime::BuildIslandCpu 注入 desc.id；未注入时沿用 1 兜底）
    void SetIslandId(uint32_t islandId);
    uint8_t IslandId() const { return m_islandId; }

    // 按 id 找（返回 -1 表示没找到）
    int FindById(const std::string& id) const;

    // 最近可交互物（pos 距离 < interactRadius 且状态 Available）；返回索引或 -1
    // B-10：推块用「当前推动位置」判定（石块每档都在动，不能用 ini 起点）
    int NearestAvailable(float x, float z) const;

    // 玩家按 E 交互：对 idx 执行（Available→Done，触发对应事件）；返回是否真的交互了
    // B-10：带槽位的推块每按一次推进 pushStep（未到位保持 Available），到位才转 Done
    bool Trigger(uint16_t idx, const PlayerPose& player);

    // B-10 收尾：推块每档 0.3 s 缓动——每帧推进；每档落地的瞬间补一次 InteractableChanged(param=2)
    //   （C 的 BlockPushed 音效点），最后一档落地才走 Done 流程（解锁前置 / ObjectiveChanged 同旧逻辑）。
    //   缓动期间再按 E 只是往 m_pushDist 排队下一档，视觉位置连续，不会跳档。
    void Update(float deltaSeconds);
    // 推块缓动是否进行中（日志/自检用）
    bool PushAnimating(uint16_t idx) const;

    // B-10：推块行程查询——已推进距离（米）、起点→槽位总距离（0 = 无槽位）
    float PushProgress(uint16_t idx) const;
    float PushTotalDist(uint16_t idx) const;
    // B-10：推块当前世界位置（沿起点→槽位按进度插值）；无槽位返回 false（由 WorldRuntime 走旧兜底）
    bool PushWorldPos(uint16_t idx, float& outX, float& outZ) const;
    // B-10：当前还需几档（向上取整）；无槽位或已到位返回 0
    int PushStepsLeft(uint16_t idx) const;

    // 事件队列：A 每帧取走并清空
    const std::vector<WorldEvent>& Events() const { return m_events; }
    void DrainEvents(std::vector<WorldEvent>& out);   // 把 m_events 追加到 out，再清空 m_events

    // 状态查询
    InteractState State(uint16_t idx) const;
    const InteractableDesc& Desc(uint16_t idx) const { return m_items[idx]; }
    size_t Count() const { return m_items.size(); }

    // P2 V-17 可选 save.ini：读档恢复——直接把某个交互物的状态与推块行程落到存档那一刻：
    //   · 不产生任何事件（读档不该刷横幅/音效），也不重走前置链（Done 的就直接 Done）
    //   · 推块把逻辑进度与视觉进度一起对齐到 pushDist（无缓动），槽位到位就按 Done 处理
    //   · pushDist 超出「起点→槽位总长」时按总长截断；无槽位的推块忽略 push
    void RestoreState(uint16_t idx, InteractState state, float pushDist);

    // 登顶判定：玩家进入山顶半径 + 所有"必经交互"已 Done
    // requiredIds 由关卡数据指定（空 = 只看位置）；summitPos/summitRadius 来自 IslandDesc
    bool CheckSummit(const PlayerPose& player, float summitX, float summitZ, float summitRadius,
                     const std::vector<std::string>& requiredIds);

    // B-11：登顶是否已触发（用于日志/自检；CheckSummit 内置「只触发一次」）
    bool SummitReached() const { return m_summitReached; }

    // 存档点：当前最近激活石灯位置（供 A 的 R 键回退用）；无则返回 false
    bool LastSavePoint(float& outX, float& outZ) const;
    // G13：把存档点写进交互系统（GameSession 的 m_saveX/Z 反向同步用），两处坐标不再各存一份
    void SetSavePoint(float x, float z);

    void LogSummary() const;

private:
    std::vector<InteractableDesc> m_items;
    std::vector<InteractState> m_states;
    std::vector<float> m_pushDist;   // B-10：推块已推进距离（米，与 m_items 同下标）
    // B-10 收尾：推块缓动状态（与 m_items 同下标）——PushWorldPos 用视觉进度 m_pushVis，
    //   逻辑进度 m_pushDist 才是「已排队到哪一档」，两者在落地那帧对齐。
    std::vector<float> m_pushVis;      // 视觉进度（米，缓动中的当前渲染位置）
    std::vector<float> m_pushFrom;     // 当前档缓动起点（米）
    std::vector<float> m_pushSegEnd;   // 当前档缓动终点（米）
    std::vector<float> m_pushAnimT;    // 当前档已缓动秒数
    std::vector<uint8_t> m_pushAnim;   // 1 = 缓动进行中
    std::vector<WorldEvent> m_events;
    uint8_t m_islandId = 1;   // B-12：事件归属岛 id（SetIslandId 注入）
    bool m_summitReached = false;
    float m_saveX = 0.0f, m_saveZ = 0.0f;
    bool m_hasSave = false;

    void PushEvent(EventType type, uint16_t id, float x, float y, float z, float param = 0.0f);
    // B-10 收尾：Done 流程（状态置 Done + 对应事件 + 解锁后续前置 + ObjectiveChanged）
    void CompleteInteraction(uint16_t idx);
};

}  // namespace si
