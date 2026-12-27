#include "gameplay/GameSession.h"

#include "core/Input.h"
#include "core/Log.h"
#include "scene/Terrain.h"

#include <cmath>

namespace si {

void GameSession::Init(const Terrain& terrain) {
    m_mode = GameMode::OnFoot;
    m_mapOpen = false;
    m_roam = false;
    // 默认导航状态：首岛、无提示、无海图（C 画占位）
    m_nav = NavState{};
    m_nav.activeIsland = m_activeIsland;
    m_nav.map = nullptr;
    // P1 过渡（V-10 最小填充）：真实模式罗盘常开（数据源改用 GameSession 后若为 false 会导致
    // 非漫游态罗盘/目标箭头整个不画）；海图 / 漫游由叠层按 mapOpen / roam 自行隐藏
    m_nav.showCompass = true;
    m_nav.promptKey = nullptr;
    m_nav.mapOpen = false;
    m_nav.mapZoom = 1.0f;

    // A-04：角色控制器初始化（出生点贴地形）
    m_player.Init(terrain);
    // A-05：船控制器初始化（出生点浅水区）
    m_boat.Init(terrain);

    // A-07：数据驱动出生点——沿 +Z（南）扫描地形高度场：
    //   角色生在「最后一个可走沙滩点」（h > 0.3 m）往回 3 m；
    //   船生在「第一个足够深的水域点」（h < -1.0 m，吃水 0.9 m 不搁浅）。
    // 这样角色与船只隔一小段浅滩，走几步即可上船（上船半径 2.6 m）。
    float shoreZ = 0.0f;
    float waterZ = 0.0f;
    for (float z = 100.0f; z <= 210.0f; z += 1.0f) {
        const float h = terrain.HeightAt(0.0f, z);
        if (h > 0.3f) shoreZ = z;
        if (h < -1.0f && waterZ == 0.0f) waterZ = z;
    }
    if (shoreZ > 0.0f && waterZ > 0.0f) {
        m_saveX = 0.0f;
        m_saveZ = waterZ - 2.5f;  // 出生点直接落在上船半径（2.6 m）内：出生按 F 即可上船
        m_boatSpawnX = 0.0f;
        m_boatSpawnZ = waterZ;
        m_player.TeleportTo(m_saveX, m_saveZ, terrain);
        m_boat.PlaceAt(0.0f, waterZ, terrain);
        LogInfo("[A-07] 出生点：角色 (%.0f, %.0f)  船 (0, %.0f)  相距 %.1f m",
                m_saveX, m_saveZ, waterZ, waterZ - m_saveZ);
    } else {
        LogInfo("[A-07] 出生点扫描失败（shoreZ=%.0f waterZ=%.0f），沿用默认", shoreZ, waterZ);
    }

    // P0 V-05：--start=boat 真正生效——出生即在船上（Sailing 模式；角色站到船位、不显示）
    if (m_startOnBoat) {
        m_player.TeleportTo(m_boatSpawnX, m_boatSpawnZ, terrain);
        m_boat.PlaceAt(m_boatSpawnX, m_boatSpawnZ, terrain);
        m_mode = GameMode::Sailing;
        m_teleported = true;
        LogInfo("[P0/V-05] --start=boat：出生在船上 (%.0f, %.0f) mode=Sailing", m_boatSpawnX, m_boatSpawnZ);
    }

    LogInfo("GameSession 初始化（A-01 空壳 / A-02 动作映射 / A-04 角色 / A-05 船）：demoNav=%d demoUi=%d island=%d style=%d startBoat=%d mode=%d",
            m_demoNav ? 1 : 0, m_demoUi ? 1 : 0, m_activeIsland, m_styleIndex, m_startOnBoat ? 1 : 0,
            static_cast<int>(m_mode));
}

bool GameSession::Update(float deltaSeconds, const Input& rawInput, const Terrain& terrain) {
    // 1) 动作映射（mapOpen / roam 状态在本轮内还是上一帧的值，先翻译再翻状态）
    //    P0.5：roam=true 时 GameInput 只输出 roamTogglePressed / backPressed，所有游玩动作为零
    m_actions = m_input.Poll(rawInput, m_mapOpen, m_roam);

    // 1.5) P0.5 漫游镜头：Tab 开关（海图打开 / 上下船过渡中忽略；后续开场·结算运镜同由 CanToggleRoam 拦）
    if (m_actions.roamTogglePressed && CanToggleRoam()) {
        SetRoam(!m_roam);
    }

    // 1.6) 漫游态：冻结玩法（角色/船/交互/R 存档/海图/M 全部不处理，不滑行），
    //      只推进世界时钟（水波 / 风摆 / 云 / 罗盘横幅队列照常走）；相机由 Renderer 以 Orbit 自由驱动
    if (m_roam) {
        m_nav.timeSeconds += deltaSeconds;
        m_nav.mapOpen = false;
        // 漫游中叠层隐藏提示；清掉提示字段避免退出瞬间残留
        m_nav.hasPrompt = false;
        m_nav.promptKey = nullptr;
        return false;
    }

    // 2) mapOpen 状态机（P0 V-01：开关由这里统一管；Esc 的「先关图再退出」由
    //    Renderer::HandleBack → SetMapOpen(false) 在 main 主循环先处理，这里不再管 Esc）
    if (m_actions.toggleMapPressed) {
        m_mapOpen = !m_mapOpen;
    }

    // 3) A-04/A-05/A-07：驱动角色/船控制器（海图打开或过渡期冻结操控）
    if (m_mode == GameMode::Transition) {
        // 过渡期：船无输入滑行（速度自然衰减），角色冻结，倒计时结束切目标模式
        m_transTimer -= deltaSeconds;
        if (m_transTimer <= 0.0f) {
            m_mode = m_transTo;
            LogInfo("[A-07] 过渡完成 → mode=%d", (int)m_mode);
        }
        GameActions idle{};
        m_boat.Update(deltaSeconds, idle, terrain);
    } else if (!m_mapOpen) {
        // E 边沿：上/下船（带规则判定）
        if (m_actions.interactPressed) {
            // 拒绝提示节流：0.5 s 最多一条，避免按住 E 刷屏（P0 V-06：去掉 static 局部，改成员）
            const float dist = fabsf(m_player.Pose().z - m_boat.Pose().z);
            if (m_mode == GameMode::OnFoot && dist > kBoardRadius && m_rejectCooldown > 0.0f) {
                m_rejectCooldown -= deltaSeconds;
            } else {
                TryBoardOrLand(terrain);
                m_rejectCooldown = 0.5f;
            }
        }
        // R 边沿：重置场景（任何模式可用：角色回存档点、船回出生水域、模式归 OnFoot）
        if (m_actions.resetPressed) {
            ResetToSavePoint(terrain);
        }
        if (m_mode == GameMode::OnFoot) {
            m_player.Update(deltaSeconds, m_actions, terrain);
        } else {
            m_boat.Update(deltaSeconds, m_actions, terrain);
        }
    }

    // 4) 同步 NavState（A 每帧填、C 消费）
    m_nav.timeSeconds += deltaSeconds;
    m_nav.mapOpen = m_mapOpen;
    m_nav.activeIsland = m_activeIsland;
    m_nav.player = m_player.Pose();
    m_nav.boat = m_boat.Pose();
    m_nav.onBoat = (m_mode == GameMode::Sailing) ||
                   (m_mode == GameMode::Transition && m_transTo == GameMode::Sailing);
    // 靠岸判定：驾船中、近岸慢速才可下船
    m_nav.canLand = (m_mode == GameMode::Sailing) &&
                    (fabsf(m_boat.Pose().speed) < kLandMaxSpeed) &&
                    (m_boat.Pose().depth > kLandMinDepth);

    // P1 过渡（V-10 最小填充，只依赖 A 侧现有数据；WorldRuntime 接线后由交互物/关卡目标替换）：
    //   ① 提示：步行且在上船半径内 → BOARD；航行且满足下船条件 → LAND（与 TryBoardOrLand 判定同源）；
    //   ② 目标：步行侧指向船（回船导航），航行侧指向岛心（回岛导航）；
    //   ③ viewYaw（罗盘对齐）由 Renderer 按相机视线方向写入；海图底图 / 事件横幅仍待 P1。
    const float pdx = m_player.Pose().x - m_boat.Pose().x;
    const float pdz = m_player.Pose().z - m_boat.Pose().z;
    m_nav.canBoard = (m_mode == GameMode::OnFoot) && (pdx * pdx + pdz * pdz <= kBoardRadius * kBoardRadius);
    m_nav.hasPrompt = false;
    m_nav.promptKey = nullptr;
    if (!m_mapOpen) {
        if (m_mode == GameMode::OnFoot && m_nav.canBoard) {
            m_nav.hasPrompt = true;
            m_nav.promptKey = "BOARD";
        } else if (m_mode == GameMode::Sailing && m_nav.canLand) {
            m_nav.hasPrompt = true;
            m_nav.promptKey = "LAND";
        }
    }
    const bool onFootSide = (m_mode == GameMode::OnFoot) ||
                            (m_mode == GameMode::Transition && m_transTo == GameMode::OnFoot);
    if (onFootSide) {
        m_nav.objectiveX = m_boat.Pose().x;
        m_nav.objectiveZ = m_boat.Pose().z;
    } else {
        m_nav.objectiveX = 0.0f;   // 岛心（与岛体同心）
        m_nav.objectiveZ = 0.0f;
    }
    const float refX = m_nav.onBoat ? m_nav.boat.x : m_nav.player.x;
    const float refZ = m_nav.onBoat ? m_nav.boat.z : m_nav.player.z;
    m_nav.objectiveIsland = m_activeIsland;
    m_nav.objectiveDist = hypotf(m_nav.objectiveX - refX, m_nav.objectiveZ - refZ);
    m_nav.objectiveBearing = BearingFromDir(m_nav.objectiveX - refX, m_nav.objectiveZ - refZ);
    return false;   // P0 V-01：退出由 main 的 HandleBack 统一判定，不再经 GameSession 上报
}

// ── A-07：上下船规则判定 ──
void GameSession::TryBoardOrLand(const Terrain& terrain) {
    if (m_mode == GameMode::OnFoot) {
        const PlayerPose& pp = m_player.Pose();
        const BoatPose& bp = m_boat.Pose();
        const float dx = pp.x - bp.x;
        const float dz = pp.z - bp.z;
        if (dx * dx + dz * dz <= kBoardRadius * kBoardRadius) {
            BeginTransition(GameMode::Sailing);
        } else {
            LogInfo("[A-07] 上船拒绝：距船 %.1f m > %.1f m", sqrtf(dx * dx + dz * dz), kBoardRadius);
        }
    } else if (m_mode == GameMode::Sailing) {
        const BoatPose& bp = m_boat.Pose();
        if (fabsf(bp.speed) < kLandMaxSpeed && bp.depth > kLandMinDepth) {
            // 下船：沿"船→岛心"方向找第一个可涉水点（h > -0.75 m）放角色，
            // 避免角色站在船位的水下地形里（hero 会被水面没过）
            const float len = sqrtf(bp.x * bp.x + bp.z * bp.z);
            float dirX = 0.0f, dirZ = 0.0f;
            if (len > 1e-3f) { dirX = -bp.x / len; dirZ = -bp.z / len; }
            float px = bp.x, pz = bp.z;
            for (float step = 0.5f; step <= 6.0f; step += 0.5f) {
                const float tx = bp.x + dirX * step;
                const float tz = bp.z + dirZ * step;
                px = tx;
                pz = tz;
                if (terrain.HeightAt(tx, tz) > -0.75f) break;
            }
            m_player.TeleportTo(px, pz, terrain);
            m_teleported = true;
            BeginTransition(GameMode::OnFoot);
        } else {
            LogInfo("[A-07] 下船拒绝：speed=%.1f m/s depth=%.1f m（需靠岸且慢速）", bp.speed, bp.depth);
        }
    }
}

void GameSession::BeginTransition(GameMode to) {
    m_transTo = to;
    m_transTimer = kTransitionDuration;
    m_mode = GameMode::Transition;
    LogInfo("[A-07] 开始过渡 → %s（%.1f s）", to == GameMode::Sailing ? "Sailing" : "OnFoot", kTransitionDuration);
}

void GameSession::ResetToSavePoint(const Terrain& terrain) {
    m_player.TeleportTo(m_saveX, m_saveZ, terrain);
    m_boat.PlaceAt(m_boatSpawnX, m_boatSpawnZ, terrain);
    // 强制归位：模式/过渡/海图/漫游全清（重置场景 = 回到刚开局状态）
    m_mode = GameMode::OnFoot;
    m_transTo = GameMode::OnFoot;
    m_transTimer = 0.0f;
    m_mapOpen = false;
    m_roam = false;
    m_teleported = true;
    m_sceneReset = true;
    LogInfo("[A-07] R 重置场景：角色 (%.0f, %.0f) 船 (%.0f, %.0f) mode=OnFoot",
            m_saveX, m_saveZ, m_boatSpawnX, m_boatSpawnZ);
}

// ── P0.5：漫游镜头状态（Tab 开关；玩法冻结，相机由 Renderer → Camera::EnterRoamFromFollow 接管） ──
bool GameSession::CanToggleRoam() const {
    return !m_mapOpen && (m_mode == GameMode::OnFoot || m_mode == GameMode::Sailing);
}

void GameSession::SetRoam(bool on) {
    if (m_roam == on) return;
    if (on && !CanToggleRoam()) {
        LogInfo("[P0.5] 漫游镜头忽略：当前不可进入（mapOpen=%d mode=%d）", m_mapOpen ? 1 : 0,
                static_cast<int>(m_mode));
        return;
    }
    m_roam = on;
    if (on) {
        // 进入即清角色/船速度，丢弃当前移动输入（不滑行）；位置 / 朝向 / 存档点 / 阶段进度不变
        m_player.Stop();
        m_boat.Stop();
        const PlayerPose& pp = m_player.Pose();
        const BoatPose& bp = m_boat.Pose();
        LogInfo("[P0.5] 进入漫游镜头：冻结玩法 mode=%d 角色(%.1f, %.1f) 船(%.1f, %.1f)",
                static_cast<int>(m_mode), pp.x, pp.z, bp.x, bp.z);
    } else {
        LogInfo("[P0.5] 退出漫游镜头：回到游玩（Follow 相机，位置/朝向/进度不变）");
    }
}

void GameSession::ToggleRoam() { SetRoam(!m_roam); }

}  // namespace si
