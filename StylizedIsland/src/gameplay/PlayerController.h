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
class WorldRuntime;
struct GameActions;  // 前置声明（struct，与 GameInput.h 一致）

class PlayerController {
public:
    void Init(const Terrain& terrain);

    // P1 V-07：世界运行时（QuerySurface 高度查询 + V-08 交互物 XZ 碰撞）；nullptr 时退回纯 Terrain
    void SetWorld(const WorldRuntime* world) { m_world = world; }

    // A-07：传送（R 回存档点/下船放置/切岛），y = 地形高度，保持朝向
    void TeleportTo(float x, float z, const Terrain& terrain);

    // P2 V-18：推块跟随——石块缓动时把同帧位移同步给紧贴它身后推它的玩家。
    //   目标点不可站（坡度/水深/交互物碰撞）或台阶过大时不动，返回是否真的挪了。
    bool Nudge(float dx, float dz, const Terrain& terrain);

    // P0.5：进入漫游镜头时清速度（丢弃移动输入，不滑行；位置/朝向不变）
    void Stop() { m_pose.speed = 0.0f; }

    // P1 V-11：交互时角色自动面向目标（XZ 平面，forward=(sin yaw, cos yaw)）
    void FaceToward(float x, float z);

    // 第三人称相机相对移动：viewYaw = 相机视线水平朝向（forward=(sin,cos)）。
    // 由 GameSession 每帧注入（取 NavState.viewYaw，即 Renderer 相机更新后写回的相机朝向）
    void SetViewYaw(float viewYaw) { m_viewYaw = viewYaw; }

    // 每帧调用：消费 GameActions，更新 PlayerPose（输出给 GameSession/NavState/相机）
    void Update(float deltaSeconds, const GameActions& actions, const Terrain& terrain);

    const PlayerPose& Pose() const { return m_pose; }

private:
    PlayerPose m_pose{};
    float m_yaw = 0.0f;         // 角色朝向（弧度；forward=(sin yaw, 0, cos yaw)）
    float m_viewYaw = 0.0f;     // 相机视线水平朝向（移动输入相对它解释；默认 0 = +Z）
    const WorldRuntime* m_world = nullptr;   // 弱引用（Renderer 持有 WorldRuntime，生命周期更长）
};

}  // namespace si
