#pragma once
// ─────────────────────────────────────────────────────────────
// PlayerController — 角色控制器（A-04）
// 胶囊 r0.35 / h1.6；贴地行走 4.2 m/s、跑 6.4 m/s；坡度 ≤38°、台阶 0.45 m、涉水 ≤0.8 m 阻挡。
// 本阶段（A-04）：行走高度/坡度直接接 Terrain::HeightAt/NormalAt（纯地形）；
//                 覆盖层（桥/台阶/栈道）由 B-05 的 WorldRuntime::QuerySurface 接管，后续替换。
// ─────────────────────────────────────────────────────────────
#include "gameplay/GameContract.h"

namespace si {

class Terrain;
struct GameActions;  // 前置声明（struct，与 GameInput.h 一致）

class PlayerController {
public:
    void Init(const Terrain& terrain);

    // A-07：传送（R 回存档点/下船放置/切岛），y = 地形高度，保持朝向
    void TeleportTo(float x, float z, const Terrain& terrain);

    // P0.5：进入漫游镜头时清速度（丢弃移动输入，不滑行；位置/朝向不变）
    void Stop() { m_pose.speed = 0.0f; }

    // 每帧调用：消费 GameActions，更新 PlayerPose（输出给 GameSession/NavState/相机）
    void Update(float deltaSeconds, const GameActions& actions, const Terrain& terrain);

    const PlayerPose& Pose() const { return m_pose; }

private:
    PlayerPose m_pose{};
    float m_yaw = 0.0f;  // 角色朝向（弧度；forward=(sin yaw, 0, cos yaw)）
};

}  // namespace si
