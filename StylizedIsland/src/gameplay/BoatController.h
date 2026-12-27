#pragma once
// ─────────────────────────────────────────────────────────────
// BoatController — 船驾驶与动力学（A-05）
// W/S 油门、A/D 舵角平滑；惯性/阻力/转向角速度随速；吃水 0.9 m，浅滩搁浅可倒车脱困。
//
// 风之杖标准（A-03 收尾）：
//   - headingYaw 是唯一的水平航向角，与相机 yaw/pitch 完全解耦；
//   - 移动方向 = 水平 forward = (sin headingYaw, 0, cos headingYaw)；
//   - A/D 只改 headingYaw（乘 dt），不产生侧移；
//   - headingYaw 卷绕到 [-π, π)，不会无限累加导致模型一直转；
//   - 海浪 bob 只做视觉摇摆，不参与航向/移动计算。
// ─────────────────────────────────────────────────────────────
#include "gameplay/GameContract.h"

namespace si {

class Terrain;
class WorldRuntime;
struct GameActions;

class BoatController {
public:
    // P1 V-07：世界运行时（QuerySurface 高度/水深口径）；nullptr 时退回纯 Terrain
    void SetWorld(const WorldRuntime* world) { m_world = world; }

    // 运动基准：forward = (sin headingYaw, 0, cos headingYaw)（契约定义，headingYaw 即船头世界朝向）。
    static constexpr float BOAT_FORWARD_AXIS_Z = 1.0f;

    // 模型渲染修正：小船模型本地船头轴为 +X（实测两次对拍确认），与本地 +Z 差 90°。
    // XMMatrixRotationY(ψ) 作用于本地 +X 得世界方向 (cos ψ, 0, -sin ψ)，
    // 要让船头 = (sin h, 0, cos h)，需 ψ = h - π/2。
    // 若实机按 W 船倒着开（船头与移动反向），把此常量改成 +π/2 即可。
    static constexpr float BOAT_MODEL_YAW_OFFSET = -1.5707963f;  // -90°

    void Init(const Terrain& terrain);

    // A-07：把船摆到指定点（数据驱动出生点：第一个足深水域），朝向岛心
    void PlaceAt(float x, float z, const Terrain& terrain);

    // P0.5：进入漫游镜头时清速度/舵角（不滑行；位置/朝向不变）
    void Stop() {
        m_speed = 0.0f;
        m_rudder = 0.0f;
        m_pose.speed = 0.0f;
        m_pose.rudder = 0.0f;
    }

    // 每帧调用：消费 GameActions，更新 BoatPose（输出给 GameSession/NavState/相机）
    void Update(float deltaSeconds, const GameActions& actions, const Terrain& terrain);

    const BoatPose& Pose() const { return m_pose; }

    // 当前水平航向角（弧度，已卷绕到 [-π, π)），供相机回正用
    float HeadingYaw() const { return m_headingYaw; }

    // ── A-06 船尾航迹：环形缓冲采样（0.12 s 一点、寿命 2.5 s、上限 24 点） ──
    // 点数上限与 WaterPass 的 kWakeMaxPoints 一致（gameplay 不 include passes，双端各持常量）
    static constexpr int kWakeMax = 24;
    static constexpr float kWakeSampleInterval = 0.12f;
    static constexpr float kWakeLifetime = 2.5f;
    static constexpr float kWakeMinSpeed = 0.6f;  // 低于此速度不采样（靠岸/静止不留航迹）

    struct WakeSample {
        float x;
        float z;
        float birth;  // 采样时刻（秒，GameSession 时钟）
        float pad;
    };

    // 有效采样（环形顺序：新点覆盖最旧位，着色器逐点独立处理、与顺序无关），供 Renderer 每帧填 WakeConstantsCB
    const WakeSample* WakeSamples() const { return m_wake; }
    int WakeCount() const { return m_wakeCount; }
    float WakeTime() const { return m_worldTime; }

private:
    BoatPose m_pose{};
    float m_headingYaw = 0.0f;  // 唯一水平航向角（弧度，卷绕）
    float m_speed = 0.0f;       // 当前速度（m/s）
    float m_rudder = 0.0f;      // 当前舵角（-1..1）
    const WorldRuntime* m_world = nullptr;   // 弱引用（Renderer 持有 WorldRuntime，生命周期更长）

    // 航迹环形缓冲
    WakeSample m_wake[kWakeMax]{};
    int m_wakeHead = 0;    // 下一个写入位（覆盖最旧点）
    int m_wakeCount = 0;   // 有效点数（≤ kWakeMax）
    float m_wakeTimer = 0.0f;   // 距上次采样累计时间
    float m_worldTime = 0.0f;   // 本控制器时钟（累计 dt，与 gFrame.cameraPosition.w 同步增长）

    // 把角度卷绕到 [-π, π)
    static float WrapAngle(float a);
};

}  // namespace si
