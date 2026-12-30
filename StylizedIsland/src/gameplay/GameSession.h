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
#include "gameplay/FallRespawn.h"
#include "gameplay/GameFlow.h"
#include "gameplay/GameInput.h"
#include "gameplay/HeroAnim.h"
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

    // P2 V-12：第一关流程状态机（阶段 / 目标点 / 通关用时）；阶段变化事件已并入 DrainWorldEvents
    const GameFlow& Flow() const { return m_flow; }

    // ── P2 V-14 开场运镜 / V-15 登顶结算（流程演出；相机由 Renderer 按这些状态驱动，玩法冻结） ──
    // 开场：流程仍在 Intro 阶段（3 s=kFlowIntroSeconds），期间不接收移动/交互/海图/漫游；任意键跳过
    // （未加载岛时 GameFlow 不推进，这里直接视为无开场，避免把玩法永久冻住）
    bool IntroActive() const { return m_flow.Inited() && m_flow.IntroActive(); }
    float IntroProgress() const { return m_flow.IntroProgress(); }
    void SkipIntro() { m_flow.SkipIntro(); }

    // 登顶结算：Result（环绕运镜 + 金色横幅 + 面板）→ 面板按 E 关闭 → ResultReturn（镜头收束）→ None
    // P2 V-17：Respawn = 落水/越界/掉出世界的短表现（角色下沉 + 镜头轻晃），结束后回当前存档点。
    enum class CineKind : uint8_t { None = 0, Result = 1, ResultReturn = 2, Respawn = 3 };
    static constexpr float kResultOrbitSeconds = 3.6f;     // 环绕运镜时长
    static constexpr float kResultPanelDelay = 1.1f;       // 环绕开始后多久弹出结算面板
    static constexpr float kResultReturnSeconds = 0.55f;   // 面板关闭后镜头收束回 Follow 的时长
    CineKind Cine() const { return m_cine; }
    float CineSeconds() const { return m_cineSeconds; }
    // 收束阶段自己的计时（面板可能在环绕结束后很久才被关闭，收束时长必须从关闭那一刻起算）
    float CineReturnSeconds() const { return m_cineReturnSeconds; }
    bool CineBusy() const { return IntroActive() || m_cine != CineKind::None; }
    bool ResultPanelVisible() const {
        return m_cine == CineKind::Result && m_cineSeconds >= kResultPanelDelay;
    }
    // ── P2 V-17：落水/越界/掉出世界的短表现（Renderer 据此下沉 hero、轻晃 Follow 机位）──
    bool RespawnActive() const { return m_cine == CineKind::Respawn; }
    float RespawnProgress() const {
        if (!RespawnActive()) return 1.0f;
        const float t = m_cineSeconds / kFallRespawnSeconds;
        return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    }
    float RespawnSink() const {
        if (!RespawnActive()) return 0.0f;
        const float p = RespawnProgress();
        return -kFallSinkDepth * p * p;   // 加速下沉
    }

    // 结算面板数据（用时取 GameFlow::Elapsed()；收集数取世界运行时当前计数）
    uint32_t CollectedCount() const;
    uint32_t CollectibleTotal() const;
    bool LanternLit() const;

    // A-04：角色位姿（Follow 相机与 NavState 都读这个）
    const PlayerController& Player() const { return m_player; }
    PlayerController& Player() { return m_player; }

    // P1.5 H-06/H-07：主角逐帧顶点动画状态（Renderer 每帧取 Pose() 写进帧常量与道具 pass）
    const HeroAnim& Hero() const { return m_heroAnim; }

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

    // A-07：存档点复位（R / P2 V-17 落水重生共用）——角色回存档点、船回出生水域、模式归 OnFoot、关海图；
    // 存档点/船出生点由 Init 数据驱动扫描得出（坐标权威仍在 InteractableSystem::SavePoint）
    void ResetToSavePoint(const Terrain& terrain, const char* cause = "R");

    // P2 V-19：关卡重开（R）——世界进度（交互物/收集/海图迷雾）+ 流程状态机 + 角色/船/存档点 +
    //   演出状态全部回到刚启动；Renderer 消费 ConsumeLevelRestart 后用 Reset() 复位收集物可视。
    void RestartLevel(const Terrain& terrain);

    // ── P2 V-17 可选：save.ini 落盘存档 ──────────────────────────────────
    //   路径固定为 %LOCALAPPDATA%\StylizedIsland\save.ini（启动器会把 bin 镜像到别的目录再跑，
    //   写在 exe 同级会随镜像丢失）。写的是**可推导的进度状态**，不是画面/相机：
    //     island / 流程阶段 / 用时 / 每个交互物状态与推块行程 / 收集物掩码 / 存档点坐标
    //   读取时机：Update 的第一帧（此时世界、交互物、存档点都已初始化完）；
    //   读档后角色站回存档点（灯位或出生点），玩法状态与横幅都按存档那一刻还原。
    //   坏档/版本不符/岛不匹配 → 直接忽略并从头开始（只打一条日志，不中断启动）。
    bool TryLoadSave(const Terrain& terrain);

    // P2 V-19：关卡重开边沿（Renderer 消费后清零 → 复位收集物视觉 / 作废 TAA）
    bool ConsumeLevelRestart() {
        const bool v = m_levelRestart;
        m_levelRestart = false;
        return v;
    }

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
    // P2 V-17 可选：save.ini 的内部状态与节流
    //   · 进度变化（交互/收集）只置脏，Update 里最多每 kSaveFlushInterval 秒落盘一次，
    //     避免连按 E 推块时每帧写文件
    //   · m_saveLoaded 保证读档只做一次（第一帧世界就绪后）
    static constexpr float kSaveFlushInterval = 0.8f;
    bool m_saveLoaded = false;
    bool m_saveDirty = false;
    float m_saveFlushTimer = 0.0f;
    void MarkSaveDirty() { m_saveDirty = true; }
    void WriteSave() const;   // 落盘（内部用；无存档点/未加载岛时也能写，只是内容偏空）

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
    bool m_levelRestart = false;   // P2 V-19：整关重开边沿（Renderer 复位收集物视觉）

    // A-07：存档点与船出生水域（Init 时数据驱动扫描得出；B-06 存档系统落地后替换）
    float m_spawnX = 0.0f;   // P2 V-19：出生点（重开回这里；存档点会被石灯改成灯位，不能复用）
    float m_spawnZ = 30.0f;
    float m_saveX = 0.0f;
    float m_saveZ = 30.0f;
    float m_boatSpawnX = 0.0f;
    float m_boatSpawnZ = 200.0f;

    // A-07：上下船规则判定与过渡启动
    void TryBoardOrLand(const Terrain& terrain);
    void BeginTransition(GameMode to);

    // P2 V-17：落水/越界/掉出世界——判定（FallGuard）→ 短表现 → ResetToSavePoint（同一套坐标）
    void BeginFallRespawn(FallReason reason);
    FallGuard m_fall{};
    FallReason m_respawnReason = FallReason::None;

    bool m_demoNav = false;
    bool m_demoUi = false;
    int m_activeIsland = 1;
    int m_styleIndex = 0;
    bool m_startOnBoat = false;

    // P1 V-07/V-10：世界运行时（弱引用，Renderer 持有）
    WorldRuntime* m_world = nullptr;
    std::vector<WorldEvent> m_worldEvents;   // 待 Renderer 取走的事件（含启动发现岛 / 流程阶段变化）
    float m_lastRevealX = 0.0f;
    float m_lastRevealZ = 0.0f;
    bool m_revealInit = false;   // 首帧强制揭示一次

    // P2 V-18：推块跟随——缓存推块缓动前的位置（与交互物列表同下标），算同帧位移补给玩家
    std::vector<float> m_pushPrevX;
    std::vector<float> m_pushPrevZ;

    // P2 V-12：第一关流程状态机（Intro → … → Epilogue），目标点供 NavState.objective* 使用
    GameFlow m_flow;

    // P1.5：主角动画状态机（Idle/Walk/Run 循环 + 交互/劈砍/欢呼一次性动作）
    HeroAnim m_heroAnim;

    // P2 V-14/V-15：流程演出（登顶结算的环绕运镜与面板；开场由 m_flow 的 Intro 阶段承载）
    CineKind m_cine = CineKind::None;
    float m_cineSeconds = 0.0f;
    float m_cineReturnSeconds = 0.0f;   // ResultReturn 阶段已收束秒数（面板关闭那刻归零）
    bool m_resultEntered = false;   // 结算演出只进一次（阶段不可回退，防重复触发）
};

}  // namespace si
