#pragma once
// ─────────────────────────────────────────────────────────────
// GameSession — 玩法状态机（A-01 空壳 / A-02 动作映射 / A-04 接入角色）
// 当前职责：持有 OnFoot / Sailing / Transition 状态与 NavState 帧内缓冲；
//           A-02：接入 GameInput，维护 mapOpen 状态机（M 开 / M|Esc 关），
//                 Esc 边沿上报给 main 主循环决定是否退出。
//           A-04：接入 PlayerController，Follow 模式下用 PlayerPose 驱动相机。
// 后续（A-05/A-07）在此接入 BoatController / 上下船过渡。
// ─────────────────────────────────────────────────────────────
#include "gameplay/GameContract.h"
#include "gameplay/GameInput.h"
#include "gameplay/PlayerController.h"
#include "gameplay/BoatController.h"

#include <vector>

namespace si {

class Input;
class Terrain;
class WorldRuntime;

// 玩法阶段（与 NavState.onBoat 对应，A-07 扩 Transition）
enum class GameMode : uint8_t {
    OnFoot = 0,     // 步行（M8）
    Sailing = 1,    // 驾船（M9）
    Transition = 2, // 上下船过渡（A-07）
};

class GameSession {
public:
    // P1 V-07：世界运行时（交互系统 / 海图数据 / 表面查询）；必须在 Init 之前注入
    void SetWorld(WorldRuntime* world) { m_world = world; }

    void Init(const Terrain& terrain);

    // P1 V-10：取走本帧世界事件（GameSession 自己的 + WorldRuntime::DrainEvents），供 Renderer 转给叠层/音频
    void DrainWorldEvents(std::vector<WorldEvent>& out);

    // 每帧调用（A-04：先经 GameInput 翻译动作，再驱动 PlayerController，最后填 NavState）
    // 返回值：true 表示本帧收到 Esc 边沿（main 主循环据此决定退出或先关图）。
    bool Update(float deltaSeconds, const Input& rawInput, const Terrain& terrain);

    GameMode Mode() const { return m_mode; }
    bool DemoNav() const { return m_demoNav; }   // --demo-nav：A-03 用假位姿驱动 Follow
    bool DemoUi() const { return m_demoUi; }     // --demo-ui：C 用假数据画导航层
    int ActiveIsland() const { return m_activeIsland; }
    int StyleIndex() const { return m_styleIndex; }
    bool StartOnBoat() const { return m_startOnBoat; }

    // 命令行开关（main.cpp 解析后注入）
    void SetDemoNav(bool v) { m_demoNav = v; }
    void SetDemoUi(bool v) { m_demoUi = v; }
    void SetActiveIsland(int v) { m_activeIsland = v; }
    void SetStyleIndex(int v) { m_styleIndex = v; }
    void SetStartOnBoat(bool v) { m_startOnBoat = v; }

    // A 每帧填写、C 消费的导航状态（本空壳填默认值，不影响 Orbit 画面）
    const NavState& Nav() const { return m_nav; }
    NavState& Nav() { return m_nav; }

    // 本帧动作（A-04/A-05/A-03 后续消费）
    const GameActions& Actions() const { return m_actions; }

    // A-04：角色位姿（Follow 相机与 NavState 都读这个）
    const PlayerController& Player() const { return m_player; }
    PlayerController& Player() { return m_player; }

    // A-05：船位姿（Follow 相机与 NavState 都读这个）
    const BoatController& Boat() const { return m_boat; }
    BoatController& Boat() { return m_boat; }

    // 海图开关（C 的 NavOverlay 与 A 的角色/船冻结操控都读这个）
    bool MapOpen() const { return m_mapOpen; }
    void SetMapOpen(bool v) { m_mapOpen = v; }

    // P0.5：漫游镜头（Tab 开关）——开启后冻结玩法、所有按键归自由相机（Orbit）；
    // 海图打开 / 上下船过渡中不允许进入（CanToggleRoam）
    bool RoamMode() const { return m_roam; }
    bool CanToggleRoam() const;
    void SetRoam(bool on);
    void ToggleRoam();

    // A-07：上下船过渡进度（Transition 模式下 0→1；其他模式恒为 1，供相机插值）
    float TransitionT() const {
        return (m_mode == GameMode::Transition) ? (1.0f - m_transTimer / kTransitionDuration) : 1.0f;
    }
    GameMode TransitionTarget() const { return m_transTo; }

    // A-07：R 重置场景（任何模式可用）——角色回存档点、船回出生水域、模式归 OnFoot、关海图；
    // 存档点/船出生点由 Init 数据驱动扫描得出（B-06 存档系统落地后替换）
    void ResetToSavePoint(const Terrain& terrain);

    // A-07：传送边沿（R 回存档点/切岛传送置位一次，Renderer 消费后清零 → 重置 TAA 历史防残影）
    bool ConsumeTeleported() {
        const bool v = m_teleported;
        m_teleported = false;
        return v;
    }

    // A-07：场景重置边沿（仅 R 置位）——Renderer 消费后把相机重置为场景上方俯视角
    bool ConsumeSceneReset() {
        const bool v = m_sceneReset;
        m_sceneReset = false;
        return v;
    }

private:
    GameMode m_mode = GameMode::OnFoot;
    NavState m_nav{};
    GameActions m_actions{};
    GameInput m_input{};
    PlayerController m_player{};
    BoatController m_boat{};
    bool m_mapOpen = false;
    bool m_roam = false;   // P0.5：漫游镜头（冻结玩法，相机 Orbit 自由机位）

    // A-07：上下船过渡（0.7 s，过渡期冻结操控，相机在角色/船目标点间插值）
    static constexpr float kTransitionDuration = 0.7f;
    static constexpr float kBoardRadius = 2.6f;    // 上船距离（GameContract.kBoardRadius）
    static constexpr float kLandMaxSpeed = 1.5f;   // 下船最大航速
    static constexpr float kLandMinDepth = -1.5f;  // 下船最小水深（> 此值才可下船）
    GameMode m_transTo = GameMode::OnFoot;
    float m_transTimer = 0.0f;
    float m_rejectCooldown = 0.0f;   // P0 V-06：上船拒绝提示节流（原 static 局部）
    bool m_teleported = false;
    bool m_sceneReset = false;

    // A-07：存档点与船出生水域（Init 时数据驱动扫描得出；B-06 存档系统落地后替换）
    float m_saveX = 0.0f;
    float m_saveZ = 30.0f;
    float m_boatSpawnX = 0.0f;
    float m_boatSpawnZ = 200.0f;

    // A-07：上下船规则判定与过渡启动
    void TryBoardOrLand(const Terrain& terrain);
    void BeginTransition(GameMode to);

    bool m_demoNav = false;
    bool m_demoUi = false;
    int m_activeIsland = 1;
    int m_styleIndex = 0;
    bool m_startOnBoat = false;

    // P1 V-07/V-10：世界运行时（弱引用，Renderer 持有）
    WorldRuntime* m_world = nullptr;
    std::vector<WorldEvent> m_worldEvents;   // 待 Renderer 取走的事件（含启动发现岛）
    float m_lastRevealX = 0.0f;
    float m_lastRevealZ = 0.0f;
    bool m_revealInit = false;   // 首帧强制揭示一次
};

}  // namespace si
