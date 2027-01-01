#pragma once
// 世界运行时（B-01 骨架 + B-02 海图 + B-05 表面查询 + B-06 交互/事件）：
//   加载 assets/islands/island_XX.ini，持有 IslandDesc，
//   由 MapBaker 烘焙出给路线 C 消费的 IslandMapData；
//   QuerySurface 表面查询；InteractableSystem 交互物与事件队列。
// CP0 阶段只做「数据 + 自检」：不建 GPU、不碰 Renderer、不生成地形（首岛等价 no-op）。
#include "gameplay/GameContract.h"
#include <string>

#include "world/Interactable.h"
#include "world/IslandDesc.h"
#include "world/MapBaker.h"

namespace si {

class Terrain;

class WorldRuntime {
public:
    // 当前岛 ini 的绝对/相对路径：优先 exe 同级 assets/islands/，其次工作目录 assets/islands/
    static std::wstring IslandPath(uint32_t islandId);

    // 读 ini 并填充 desc（失败打 ERROR 并返回 false）
    bool LoadIsland(uint32_t islandId);

    // CPU 侧建岛：CP0 为首岛等价 no-op（沿用 Renderer 现有硬编码生成，seed/尺寸须与 desc 一致）
    // B-02：若传入 terrain（首岛等价），顺便烘焙海图；B-05：保存 terrain 供 QuerySurface 使用
    // B-06：从 desc.interactables 初始化交互系统
    bool BuildIslandCpu(class Terrain* terrain = nullptr);

    // B-05：表面查询（契约 GameContract.h）。terrain 未绑定返回 walkable=false、kind=Blocked。
    SurfaceInfo QuerySurface(float x, float z) const;

    // B-05：在 dock 附近扫描「干燥沙滩可走点」，返回最优 spawn 候选坐标。
    bool FindWalkableSpawn(float& outX, float& outZ) const;

    // B-06：交互系统访问（A 每帧调 NearestAvailable/Trigger；事件队列经 Events 取走）
    InteractableSystem& Interactables() { return m_interact; }
    const InteractableSystem& Interactables() const { return m_interact; }

    // P1 V-07/V-10：把交互系统事件队列追加到 out（A 每帧转到 m_navEvents）
    void DrainEvents(std::vector<WorldEvent>& out);

    // ── B-09：收集物 ──
    // 玩家每帧调用：进入某未拾取点半径即拾取，推 EventType::Collected（param = 拾取后的总数）；
    // 已拾取的点不再触发，计数不重复。返回本次新拾取的数量。
    // 批次7：feetY —— 传入玩家脚底高度时做「高度门」：必须与该点支撑面（地形/跳台顶面）齐平
    //   （|feetY − surface| ≤ 0.60 m）才算拾到 → 台顶奖励必须跳上跳台，站台下/旁边捡不到；
    //   省略（默认 1e9）时不做高度判定（离线 flow-sim / verify-route 的 2D 模拟用）。
    uint32_t TryCollect(float x, float z, float feetY = 1e9f);
    size_t CollectibleCount() const { return m_desc.collectibles.size(); }
    const CollectibleDesc& Collectible(uint16_t idx) const { return m_desc.collectibles[idx]; }
    bool IsCollected(uint16_t idx) const;
    uint32_t CollectedCount() const { return m_collectedCount; }

    // P2 V-19：收集物掩码（与 desc.collectibles 同下标，1 = 已拾取；Renderer 复位收集物视觉用）
    const std::vector<uint8_t>& CollectedMask() const { return m_collected; }

    // P1 V-10：探索迷雾揭示 + 附近地标标记已发现；返回新探明迷雾像素数
    uint32_t RevealFog(float wx, float wz, float radius);

    // P1 V-08/V-11：交互物当前世界位置（Push 石块推走后位置变化；其余同 ini 坐标）
    void InteractableWorldPos(uint16_t idx, float& outX, float& outZ) const;

    // P1 V-08：玩家 XZ 碰撞（未碎岩石圆 / 石灯小圆 / 石块圆），true = 该点不可站立
    bool CollidesInteractable(float x, float z, float radius) const;

    // 批次8：推块机关门——unlock_by 交互物进入槽位（Done）后开门（门体沉入地下、碰撞解除）
    bool BarrierOpen(const BarrierDesc& b) const;

    // 批次10：平台跳跃失败区——点 (x,z) 落在任一地裂/断沟（[gully.NN]）沟槽范围内（掉沟 = 跳跃失败）
    bool InJumpPit(float x, float z) const;

    // 批次2 修复：跳台侧壁碰撞——脚点比台顶低超过 stepAllow 时，footprint 内视为不可穿入的墙
    //   （地面行走传 kStepHeight：台缘台阶 ≤0.45 m 可直接走上去；空中传 0.05：低于台顶 5 cm 以上不可进，
    //     防止跳跃失败从台侧下方漂进台底）；碰撞按点判定不扩玩家半径（扩边会在台缘外留一圈卡死带）。
    bool CollidesJumpPad(float x, float z, float feetY, float stepAllow) const;

    // P2 V-19：关卡重开——交互物回初始状态、收集清零、海图迷雾/地标发现回初始（地形与海图底图不重建）
    void ResetLevel();

    // 数据自检输出（--dump-world）：字段、坐标范围、海图统计、QuerySurface 抽样、交互物
    void DumpWorld() const;

    // B-06：--verify-route 全岛关卡校验：交互链可解、前置完整、spawn/dock/summit 连通性；输出 PASS/FAIL
    bool VerifyRoute() const;

    const IslandDesc& Desc() const { return m_desc; }
    bool IslandLoaded() const { return m_loaded; }

    // B-02 海图视图：若未烘焙过则返回 nullptr；烘焙后一直有效
    const IslandMapData* Map() const { return m_mapBaked ? &m_mapBaker.Data() : nullptr; }
    const MapBaker& Baker() const { return m_mapBaker; }

private:
    // P2 V-18：--verify-route 的走路可达性扩展——把地形按 QuerySurface 口径栅格化（2 m），
    //   BFS 校验 spawn 真的走得到山顶/交互物/收集点/推块槽位/上船点，并检查岩石是否落在主路径走廊上（挡路）。
    //   校验结果直接写回 pass（FAIL 由这里打 ERROR）。
    void VerifyRouteWalkability(bool& pass) const;

    IslandDesc m_desc;
    bool m_loaded = false;
    MapBaker m_mapBaker;
    bool m_mapBaked = false;
    Terrain* m_terrain = nullptr;   // B-05：BuildIslandCpu 传入时保存，QuerySurface 用（弱引用，不拥有）
    InteractableSystem m_interact;  // B-06：交互物与事件

    // B-09：收集物拾取状态（与 desc.collectibles 同下标）与独立事件队列
    std::vector<uint8_t> m_collected;
    uint32_t m_collectedCount = 0;
    std::vector<WorldEvent> m_collectEvents;
    void PushCollectEvent(uint16_t id, float x, float y, float z, float param);
};

}  // namespace si
