#include "gameplay/GameSession.h"

#include "core/Input.h"
#include "core/Log.h"
#include "scene/Terrain.h"
#include "world/WorldRuntime.h"

#include <cmath>

namespace si {

void GameSession::Init(const Terrain& terrain) {
    m_mode = GameMode::OnFoot;
    m_mapOpen = false;
    m_roam = false;
    m_worldEvents.clear();
    m_revealInit = false;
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
    m_player.SetWorld(m_world);   // P1 V-07：QuerySurface 高度/坡度 + V-08 交互物碰撞
    m_boat.SetWorld(m_world);
    m_player.Init(terrain);
    // A-05：船控制器初始化（出生点浅水区）
    m_boat.Init(terrain);

    // P1 V-07：出生点/码头优先取岛数据（island_01.ini 的 spawn/dock，与海图地标一致）；
    //   若该点不在干燥沙滩 / 船位水深不够，退回下面沿 +Z 扫描的旧逻辑并打 WARN
    bool usedIniSpawn = false;
    if (m_world && m_world->IslandLoaded()) {
        const IslandDesc& d = m_world->Desc();
        const SurfaceInfo sp = m_world->QuerySurface(d.spawn.x, d.spawn.z);
        const SurfaceInfo dk = m_world->QuerySurface(d.dock.x, d.dock.z);
        if (sp.height > 0.2f && dk.depth > kBoatMinDepth) {
            m_saveX = d.spawn.x;
            m_saveZ = d.spawn.z;
            m_boatSpawnX = d.dock.x;
            m_boatSpawnZ = d.dock.z;
            m_player.TeleportTo(m_saveX, m_saveZ, terrain);
            m_boat.PlaceAt(m_boatSpawnX, m_boatSpawnZ, terrain);
            usedIniSpawn = true;
            // 走进路线检查：出生点及朝岛心 2m/5m 处 QuerySurface 是否可走（沙滩坡度过陡会导致原地卡住）
            const float cx = d.center.x, cz = d.center.z;
            float cdx = cx - m_saveX, cdz = cz - m_saveZ;
            const float clen = sqrtf(cdx * cdx + cdz * cdz);
            if (clen > 1e-3f) { cdx /= clen; cdz /= clen; }
            const SurfaceInfo s2 = m_world->QuerySurface(m_saveX + cdx * 2.0f, m_saveZ + cdz * 2.0f);
            const SurfaceInfo s5 = m_world->QuerySurface(m_saveX + cdx * 5.0f, m_saveZ + cdz * 5.0f);
            LogInfo("P1/V-07 出生点取自岛数据：角色 (%.1f, %.1f) h=%.2f walkable=%d  船 (%.1f, %.1f) depth=%.2f"
                    " | 朝岛心 2m:h=%.2f,walkable=%d 5m:h=%.2f,walkable=%d",
                    m_saveX, m_saveZ, sp.height, sp.walkable ? 1 : 0, m_boatSpawnX, m_boatSpawnZ, dk.depth,
                    s2.height, s2.walkable ? 1 : 0, s5.height, s5.walkable ? 1 : 0);
        } else {
            LogWarn("P1/V-07 岛数据 spawn/dock 不可用（spawn h=%.2f dock depth=%.2f），退回扫描出生点",
                    sp.height, dk.depth);
        }
    }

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
    if (!usedIniSpawn) {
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
    }

    // 第三人称转向：出生即面向岛心（相机 SnapFollowBehind 后落在角色背后 → 开局正对岛与上山方向，
    // W 直接朝岛内走；旧默认 yaw=0 朝 +Z 南/外海，开局背对岛屿）
    if (m_world && m_world->IslandLoaded()) {
        m_player.FaceToward(m_world->Desc().center.x, m_world->Desc().center.z);
    } else {
        m_player.FaceToward(0.0f, 0.0f);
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

    // P1 V-10：开局「发现新岛」事件（横幅 + 音效占位）；海图数据由 Update 每帧挂到 NavState.map
    if (m_world && m_world->IslandLoaded()) {
        WorldEvent e{};
        e.type = EventType::IslandDiscovered;
        e.islandId = static_cast<uint8_t>(m_activeIsland);
        e.x = m_nav.player.x;
        e.z = m_nav.player.z;
        e.param = 1.0f;
        m_worldEvents.push_back(e);
    }
}

// P1 V-10：取走本帧世界事件（启动发现岛 + GameSession 队列 + WorldRuntime 交互系统队列）
void GameSession::DrainWorldEvents(std::vector<WorldEvent>& out) {
    if (!m_worldEvents.empty()) {
        out.insert(out.end(), m_worldEvents.begin(), m_worldEvents.end());
        m_worldEvents.clear();
    }
    if (m_world) m_world->DrainEvents(out);
}

bool GameSession::Update(float deltaSeconds, const Input& rawInput, const Terrain& terrain) {
    // 0) 第三人称：把相机视线水平朝向（Renderer 每帧相机更新后写回 NavState.viewYaw）交给角色控制器，
    //    WASD 相对相机解释（W 朝屏幕里 / A·D 朝画面左右 / S 朝镜头走回来）
    m_player.SetViewYaw(m_nav.viewYaw);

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
        // E 边沿：优先交互物触发（P1 V-11：石灯/岩石/石块），未命中再上/下船（带规则判定）
        if (m_actions.interactPressed) {
            bool handled = false;
            if (m_world && m_mode == GameMode::OnFoot) {
                InteractableSystem& sys = m_world->Interactables();
                const int idx = sys.NearestAvailable(m_player.Pose().x, m_player.Pose().z);
                if (idx >= 0) {
                    const InteractableDesc& d = sys.Desc(static_cast<uint16_t>(idx));
                    m_player.FaceToward(d.x, d.z);   // V-11：触发时自动面向交互物
                    const char* promptKey = InteractKindToPrompt(d.kind);
                    if (sys.Trigger(static_cast<uint16_t>(idx), m_player.Pose())) {
                        LogInfo("P1/V-11 交互触发：%s promptKey=%s", d.id.c_str(), promptKey ? promptKey : "?");
                        handled = true;
                    }
                }
            }
            if (!handled) {
                // 拒绝提示节流：0.5 s 最多一条，避免按住 E 刷屏（P0 V-06：去掉 static 局部，改成员）
                const float dist = fabsf(m_player.Pose().z - m_boat.Pose().z);
                if (m_mode == GameMode::OnFoot && dist > kBoardRadius && m_rejectCooldown > 0.0f) {
                    m_rejectCooldown -= deltaSeconds;
                } else {
                    TryBoardOrLand(terrain);
                    m_rejectCooldown = 0.5f;
                }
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

    // 4) 同步 NavState（A 每帧填、C 消费；P1 V-10：挂真实海图 + 交互物提示/目标）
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
    // P1 V-10：真实海图数据视图（WorldRuntime 烘焙后一直有效；未加载时 nullptr → C 画「加载中」占位）
    m_nav.map = (m_world && m_world->IslandLoaded()) ? m_world->Map() : nullptr;

    const float pdx = m_player.Pose().x - m_boat.Pose().x;
    const float pdz = m_player.Pose().z - m_boat.Pose().z;
    m_nav.canBoard = (m_mode == GameMode::OnFoot) && (pdx * pdx + pdz * pdz <= kBoardRadius * kBoardRadius);

    // 提示优先级（V-10/V-11）：交互物（LIGHT/BREAK/PUSH）> 上船 BOARD > 下船 LAND
    int nearIdx = -1;
    if (m_world && m_mode == GameMode::OnFoot) {
        nearIdx = m_world->Interactables().NearestAvailable(m_player.Pose().x, m_player.Pose().z);
    }
    m_nav.hasPrompt = false;
    m_nav.promptKey = nullptr;
    if (!m_mapOpen) {
        if (nearIdx >= 0) {
            m_nav.hasPrompt = true;
            m_nav.promptKey = InteractKindToPrompt(m_world->Interactables().Desc(static_cast<uint16_t>(nearIdx)).kind);
        } else if (m_mode == GameMode::OnFoot && m_nav.canBoard) {
            m_nav.hasPrompt = true;
            m_nav.promptKey = "BOARD";
        } else if (m_mode == GameMode::Sailing && m_nav.canLand) {
            m_nav.hasPrompt = true;
            m_nav.promptKey = "LAND";
        }
    }

    // 目标（过渡占位，P2 目标链落地后替换）：步行侧 → 最近的 Available 交互物；无交互系统时指向船；
    // 航行侧 → 岛心（回岛）
    const bool onFootSide = (m_mode == GameMode::OnFoot) ||
                            (m_mode == GameMode::Transition && m_transTo == GameMode::OnFoot);
    float objX = 0.0f, objZ = 0.0f;
    if (m_world && m_world->IslandLoaded()) {
        objX = m_world->Desc().center.x;
        objZ = m_world->Desc().center.z;
    }
    if (onFootSide) {
        if (m_world) {
            const InteractableSystem& sys = m_world->Interactables();
            const PlayerPose& pp = m_player.Pose();
            float best = 1e30f;
            bool found = false;
            for (size_t i = 0; i < sys.Count(); ++i) {
                if (sys.State(static_cast<uint16_t>(i)) != InteractState::Available) continue;
                const InteractableDesc& d = sys.Desc(static_cast<uint16_t>(i));
                float wx = 0.0f, wz = 0.0f;
                m_world->InteractableWorldPos(static_cast<uint16_t>(i), wx, wz);
                const float dd = hypotf(wx - pp.x, wz - pp.z);
                if (dd < best) {
                    best = dd;
                    objX = wx;
                    objZ = wz;
                    found = true;
                }
            }
            if (!found) { objX = m_boat.Pose().x; objZ = m_boat.Pose().z; }
        } else {
            objX = m_boat.Pose().x;
            objZ = m_boat.Pose().z;
        }
    }
    m_nav.objectiveX = objX;
    m_nav.objectiveZ = objZ;
    const float refX = m_nav.onBoat ? m_nav.boat.x : m_nav.player.x;
    const float refZ = m_nav.onBoat ? m_nav.boat.z : m_nav.player.z;
    m_nav.objectiveIsland = m_activeIsland;
    m_nav.objectiveDist = hypotf(m_nav.objectiveX - refX, m_nav.objectiveZ - refZ);
    m_nav.objectiveBearing = BearingFromDir(m_nav.objectiveX - refX, m_nav.objectiveZ - refZ);

    // P1 V-10：探索迷雾揭示（首帧或移动 ≥2 m 揭示半径 42 m）+ 附近地标标记已发现
    if (m_world && m_world->IslandLoaded() && !m_mapOpen) {
        const float rx = m_nav.onBoat ? m_nav.boat.x : m_nav.player.x;
        const float rz = m_nav.onBoat ? m_nav.boat.z : m_nav.player.z;
        if (!m_revealInit || hypotf(rx - m_lastRevealX, rz - m_lastRevealZ) >= 2.0f) {
            m_world->RevealFog(rx, rz, 42.0f);
            m_lastRevealX = rx;
            m_lastRevealZ = rz;
            m_revealInit = true;
        }
    }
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
    // P1 V-11：若已点燃石灯（存档点），回最近石灯旁（朝岛心偏 1.4 m 避让灯体碰撞）；否则回出生存档点
    float tx = m_saveX, tz = m_saveZ;
    bool usedLantern = false;
    if (m_world) {
        float lx = 0.0f, lz = 0.0f;
        if (m_world->Interactables().LastSavePoint(lx, lz)) {
            const float cx = m_world->Desc().center.x;
            const float cz = m_world->Desc().center.z;
            const float dx = cx - lx, dz = cz - lz;
            const float len = sqrtf(dx * dx + dz * dz);
            if (len > 1e-3f) {
                tx = lx + dx / len * 1.4f;
                tz = lz + dz / len * 1.4f;
            } else {
                tx = lx;
                tz = lz;
            }
            usedLantern = true;
        }
    }
    m_player.TeleportTo(tx, tz, terrain);
    // 第三人称转向：重置后同样面向岛心（相机 SnapFollowBehind 则回到角色背后）
    if (m_world && m_world->IslandLoaded()) {
        m_player.FaceToward(m_world->Desc().center.x, m_world->Desc().center.z);
    } else {
        m_player.FaceToward(0.0f, 0.0f);
    }
    m_boat.PlaceAt(m_boatSpawnX, m_boatSpawnZ, terrain);
    // 强制归位：模式/过渡/海图/漫游全清（重置场景 = 回到刚开局状态）
    m_mode = GameMode::OnFoot;
    m_transTo = GameMode::OnFoot;
    m_transTimer = 0.0f;
    m_mapOpen = false;
    m_roam = false;
    m_teleported = true;
    m_sceneReset = true;
    LogInfo("[A-07] R 重置场景（%s）：角色 (%.1f, %.1f) 船 (%.1f, %.1f) mode=OnFoot",
            usedLantern ? "石灯存档点" : "出生存档点", tx, tz, m_boatSpawnX, m_boatSpawnZ);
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
