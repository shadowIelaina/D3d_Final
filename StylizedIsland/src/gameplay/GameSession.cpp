#include "gameplay/GameSession.h"

#include "core/Input.h"
#include "core/Log.h"
#include "scene/Terrain.h"
#include "world/WorldRuntime.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace si {
namespace {

// P2 V-18：推块跟随时「玩家算贴着石块」的距离上限（米）——必须覆盖「按 E 能交互到」的范围
//   （kInteractRadius = 2.5 m；玩家常站在 2~2.5 m 处按 E），再加一点缓冲吸收低帧率下石块单帧位移。
//   超限说明玩家是站在旁边看，不当成在推它（否则推块缓动会把路过的人一起拖走）。
constexpr float kPushFollowRadius = kInteractRadius + 0.5f;

// ── P2 V-17 可选 save.ini：路径 / 读写小工具 ──────────────────────────
//   存在**工作目录**下（与 island.log 同处）：启动器会把 bin 镜像到运行目录再把 island.log 拷回，
//   把存档放在同一层，启动器就能用同一条路径把它带回来。
//   不放 %LOCALAPPDATA%：实测该环境里进程写不了那里的新文件（ofstream 报 errno 13 EACCES）。
std::string SaveFilePath() { return std::string("save.ini"); }

// 极简 key=value 读取（忽略空行与 ; # 注释；值里的空白两端裁掉）
void ReadSaveKeyValues(const std::string& path, std::vector<std::pair<std::string, std::string>>& out) {
    std::ifstream in(path);
    if (!in) return;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);
        const char* ws = " \t";
        const size_t k0 = key.find_first_not_of(ws);
        const size_t k1 = key.find_last_not_of(ws);
        const size_t v0 = val.find_first_not_of(ws);
        const size_t v1 = val.find_last_not_of(ws);
        if (k0 == std::string::npos) continue;
        out.emplace_back(key.substr(k0, k1 - k0 + 1),
                         (v0 == std::string::npos) ? std::string() : val.substr(v0, v1 - v0 + 1));
    }
}

const std::string* SaveLookup(const std::vector<std::pair<std::string, std::string>>& kv, const std::string& key) {
    for (const auto& p : kv) {
        if (p.first == key) return &p.second;
    }
    return nullptr;
}

int SaveInt(const std::vector<std::pair<std::string, std::string>>& kv, const std::string& key, int def) {
    const std::string* v = SaveLookup(kv, key);
    return v ? std::atoi(v->c_str()) : def;
}

float SaveFloat(const std::vector<std::pair<std::string, std::string>>& kv, const std::string& key, float def) {
    const std::string* v = SaveLookup(kv, key);
    return v ? static_cast<float>(std::atof(v->c_str())) : def;
}

}  // namespace

void GameSession::Init(const Terrain& terrain) {
    m_mode = GameMode::OnFoot;
    m_mapOpen = false;
    m_roam = false;
    m_worldEvents.clear();
    m_revealInit = false;
    // P2 V-14/V-15：流程演出状态归零（开场由 GameFlow 的 Intro 阶段承载，登顶结算由 m_cine 承载）
    m_cine = CineKind::None;
    m_cineSeconds = 0.0f;
    m_resultEntered = false;
    // P2 V-17：落水/越界/掉出世界的判定与豁免清零
    m_fall.Reset();
    m_respawnReason = FallReason::None;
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
    // P2 V-19：记住出生点（重开回这里）；m_saveX/Z 之后会被点亮的石灯改写成灯位，不能当出生点用
    m_spawnX = m_saveX;
    m_spawnZ = m_saveZ;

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

    // P2 V-12：第一关流程状态机（山顶 / 码头取岛数据；目标链由交互物状态驱动）
    if (m_world && m_world->IslandLoaded()) {
        const IslandDesc& d = m_world->Desc();
        m_flow.Init(&m_world->Interactables(), d.summit.x, d.summit.z, d.summitRadius, d.dock.x, d.dock.z,
                    &d.flowOrder);
    } else {
        m_flow.Init(nullptr, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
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
    // ── P2 V-17 可选：save.ini 读档（只做一次，此时世界 / 交互物 / 存档点都已初始化完）──
    if (!m_saveLoaded) {
        m_saveLoaded = true;
        TryLoadSave(terrain);
    }

    // 0) 第三人称：把相机视线水平朝向（Renderer 每帧相机更新后写回 NavState.viewYaw）交给角色控制器，
    //    WASD 相对相机解释（W 朝屏幕里 / A·D 朝画面左右 / S 朝镜头走回来）
    m_player.SetViewYaw(m_nav.viewYaw);

    // 0.5) B-10 收尾：推块每档 0.3 s 缓动的世界时钟——放在玩法冻结（漫游/开图）之前，
    //      石块已经推出去的那一档要继续走完（落地那档补一次音效事件），不因开图/漫游卡在半路。
    //      P2 V-18：石块缓动时把同帧位移同步给「紧贴它身后推它」的玩家——旧行为是石块自己滑走、
    //      玩家原地站着（连推几档后人离石块越来越远，手感像被甩开）。跟随只补这一份位移，
    //      仍走正常行走的可站/台阶/碰撞校验（不可站就不跟，不把玩家推进水里或坡上）。
    if (m_world) {
        InteractableSystem& sys = m_world->Interactables();
        const size_t pushCount = sys.Count();
        m_pushPrevX.assign(pushCount, 0.0f);
        m_pushPrevZ.assign(pushCount, 0.0f);
        for (size_t i = 0; i < pushCount; ++i) {
            const uint16_t idx = static_cast<uint16_t>(i);
            if (sys.Desc(idx).kind != InteractKind::Push) continue;
            sys.PushWorldPos(idx, m_pushPrevX[i], m_pushPrevZ[i]);
        }
        sys.Update(deltaSeconds);
        for (size_t i = 0; i < pushCount; ++i) {
            const uint16_t idx = static_cast<uint16_t>(i);
            if (sys.Desc(idx).kind != InteractKind::Push || !sys.PushAnimating(idx)) continue;
            float bx = 0.0f, bz = 0.0f;
            if (!sys.PushWorldPos(idx, bx, bz)) continue;
            const float mx = bx - m_pushPrevX[i], mz = bz - m_pushPrevZ[i];
            const float moveLen = sqrtf(mx * mx + mz * mz);
            if (moveLen < 1e-4f) continue;
            const PlayerPose& pp = m_player.Pose();
            const float toX = m_pushPrevX[i] - pp.x, toZ = m_pushPrevZ[i] - pp.z;
            const float dist = sqrtf(toX * toX + toZ * toZ);
            // 只跟「贴着石块、且在推动轴后方」的玩家（cos ≥ 0.5 ≈ 60° 以内，侧站/远离不跟）
            if (dist > kPushFollowRadius || dist < 1e-3f) continue;
            if ((toX * mx + toZ * mz) / (dist * moveLen) < 0.5f) continue;
            m_player.Nudge(mx, mz, terrain);
        }
    }

    // 1) 动作映射（mapOpen / roam 状态在本轮内还是上一帧的值，先翻译再翻状态）
    //    P0.5：roam=true 时 GameInput 只输出 roamTogglePressed / backPressed，所有游玩动作为零
    m_actions = m_input.Poll(rawInput, m_mapOpen, m_roam);

    // 1.1) P1.5 H-06：主角动画状态机——每帧都推进（含演出/漫游冻结帧，避免姿态卡死）；
    //      驾船/上下船过渡时 onFoot=false → 角色隐藏并复位成待机
    m_heroAnim.Update(deltaSeconds, m_player.Pose(), m_mode == GameMode::OnFoot);

    // 1.2) P2 V-15：登顶结算演出（环绕运镜 + 金色横幅 + 结算面板）——期间冻结玩法，
    //      只推进演出时钟；面板弹出后按 E 关闭 → 镜头收束 kResultReturnSeconds 后回到可控状态。
    //      阶段机不受影响：结算结束后仍是 Cleared，上船后由 GameFlow 自行进入 Epilogue「乘船离岛」。
    if (m_cine != CineKind::None) {
        m_cineSeconds += deltaSeconds;
        m_nav.timeSeconds += deltaSeconds;
        m_nav.mapOpen = false;
        m_nav.hasPrompt = false;
        m_nav.promptKey = nullptr;
        if (m_cine == CineKind::Respawn) {
            // P2 V-17：下沉/轻晃表现结束 → 回当前存档点（与 R 共用 ResetToSavePoint 的同一套坐标）
            if (m_cineSeconds >= kFallRespawnSeconds) {
                const FallReason reason = m_respawnReason;
                const char* cause = (reason == FallReason::Water)    ? "V-17 落水重生"
                                    : (reason == FallReason::Bounds) ? "V-17 越界重生"
                                                                     : "V-17 掉出世界重生";
                m_cine = CineKind::None;
                m_cineSeconds = 0.0f;
                m_respawnReason = FallReason::None;
                m_fall.OnRespawned();
                ResetToSavePoint(terrain, cause);
                LogInfo("[V-17] 重生完成（%s）：已回到当前存档点", FallReasonName(reason));
            }
        } else if (m_cine == CineKind::Result && ResultPanelVisible() && m_actions.interactPressed) {
            m_cine = CineKind::ResultReturn;
            m_cineReturnSeconds = 0.0f;   // 收束从关闭这一刻起算（面板可能开很久）
            LogInfo("[V-15] 结算面板关闭（E）：镜头收束 %.2f s 后回到可控状态", kResultReturnSeconds);
        } else if (m_cine == CineKind::Result && ResultPanelVisible() && m_actions.resetPressed) {
            // P2 V-19：结算面板里按 R = 重开本关（面板文案「E 关闭 · R 重新开始本关」）
            RestartLevel(terrain);
            return false;
        } else if (m_cine == CineKind::ResultReturn) {
            m_cineReturnSeconds += deltaSeconds;
            if (m_cineReturnSeconds >= kResultReturnSeconds) {
                m_cine = CineKind::None;
                LogInfo("[V-15] 结算结束：回到可控（用时 %.2f s，收集 %u / %u），可继续上船进入「乘船离岛」",
                        m_flow.Elapsed(), CollectedCount(), CollectibleTotal());
            }
        }
        m_nav.player = m_player.Pose();
        m_nav.boat = m_boat.Pose();
        return false;
    }

    // 1.4) P2 V-14：开场运镜（kFlowIntroSeconds = 3 s）——期间冻结玩法（不接收移动/交互/海图/漫游），
    //      任意键（含鼠标键/滚轮）跳过；跳过与自然结束一样，只是让流程尽快离开 Intro，后续阶段判定不变。
    if (IntroActive()) {
        m_nav.timeSeconds += deltaSeconds;
        m_nav.mapOpen = false;
        m_nav.hasPrompt = false;
        m_nav.promptKey = nullptr;
        if (rawInput.AnyPressed()) m_flow.SkipIntro();
        m_flow.Update(deltaSeconds, false, false);
        m_flow.DrainEvents(m_worldEvents);
        // 离开 Intro 的那一帧把视角参考换回角色朝向（否则首帧仍按运镜机位的视线解释 WASD）
        if (!IntroActive()) m_nav.viewYaw = m_player.Pose().yaw;
        m_nav.player = m_player.Pose();
        m_nav.boat = m_boat.Pose();
        return false;
    }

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
                    // B-10：推块会一档一档移动，面向「石块当前位置」而不是 ini 起点
                    float fx = d.x, fz = d.z;
                    m_world->InteractableWorldPos(static_cast<uint16_t>(idx), fx, fz);
                    m_player.FaceToward(fx, fz);   // V-11：触发时自动面向交互物
                    const char* promptKey = InteractKindToPrompt(d.kind);
                    if (sys.Trigger(static_cast<uint16_t>(idx), m_player.Pose())) {
                        LogInfo("P1/V-11 交互触发：%s promptKey=%s", d.id.c_str(), promptKey ? promptKey : "?");
                        // P1.5 H-07：交互成功 → 主角播一次性动作（击碎岩石 = Chop，其余 = Interact）
                        m_heroAnim.NotifyInteract(promptKey);
                    }
                    // 命中交互物就消费这次 E：推块缓动中再按 E 只是继续排队下一档（Trigger 返回 false
                    // 时不能落到下面的上船分支，否则玩家在石块旁连按 E 会被判「上船拒绝」）
                    handled = true;
                    MarkSaveDirty();   // P2 V-17 可选：点灯/击碎/推块都会改状态与行程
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
        // R 边沿：通关后 = 整关重开（V-19）；未通关 = 回存档点（A-07）
        if (m_actions.resetPressed) {
            if (m_flow.Cleared()) {
                RestartLevel(terrain);
                return false;   // 本帧其余玩法同步不必再做（下一帧从开场重新开始）
            }
            ResetToSavePoint(terrain);
        }
        if (m_mode == GameMode::OnFoot) {
            m_player.Update(deltaSeconds, m_actions, terrain);
        } else {
            m_boat.Update(deltaSeconds, m_actions, terrain);
        }
    }

    // 3.3) P2 V-17：落水 / 走出关卡边界 / 掉出世界 → 短表现后回当前存档点
    //   判定用与行走同一份 QuerySurface（水深）与岛域边界；滞回/豁免在 FallGuard（纯逻辑，--flow-sim 覆盖）。
    //   驾船在深水是正常玩法，开图/漫游/过渡冻结玩法 → 不判定；表现期间由上面的 Cine 分支接管。
    //   批次1跳跃：滞空（onGround=false）时不判定——跳过水面不算落水；落进深水落地时
    //   PlayerController 不置 onGround，下一帧这里照常触发送回存档点。
    //   批次2 修复⑤：「掉出世界」不受 onGround 门控——滞空（含穿地形）掉到世界底面以下同样必须重生，
    //   否则 onGround 永为 false → FallGuard 永不触发 → 无限下落。
    const PlayerPose& ppNow = m_player.Pose();
    const bool fellOut = !std::isfinite(ppNow.y) || ppNow.y < kFallVoidY;
    if (m_mode == GameMode::OnFoot && !m_mapOpen && m_world && m_world->IslandLoaded() &&
        (ppNow.onGround || fellOut)) {
        const PlayerPose& pp = ppNow;
        const SurfaceInfo surface = m_world->QuerySurface(pp.x, pp.z);
        const IslandDesc& desc = m_world->Desc();
        const float half = desc.worldSize * 0.5f;
        const bool outside = std::fabs(pp.x - desc.center.x) > half - kFallBoundsMargin ||
                             std::fabs(pp.z - desc.center.z) > half - kFallBoundsMargin;
        const bool below = fellOut;
        const FallReason reason = m_fall.Update(deltaSeconds, surface.depth, outside, below);
        if (reason != FallReason::None) {
            BeginFallRespawn(reason);
            m_nav.timeSeconds += deltaSeconds;
            m_nav.mapOpen = false;
            m_nav.hasPrompt = false;
            m_nav.promptKey = nullptr;
            m_nav.player = m_player.Pose();
            m_nav.boat = m_boat.Pose();
            return false;
        }
    } else {
        m_fall.Reset();   // 驾船/过渡/开图/未加载岛：不累计（深水对船是正常状态）
    }

    // 3.4) B-09：收集物拾取（步行且未开图时按玩家位置判定；进半径即拾取并推 Collected(param=总数)）
    if (m_world && m_world->IslandLoaded() && m_mode == GameMode::OnFoot && !m_mapOpen) {
        if (m_world->TryCollect(m_player.Pose().x, m_player.Pose().z) > 0) {
            MarkSaveDirty();   // P2 V-17 可选：收集进度也是要落盘的进度
        }
    }

    // 3.5) B-11：登顶判定（每帧 OnFoot 且未开图时判定；未满足 ini 前置不触发，满足后恰好触发一次）
    //   山顶位置/半径/必经交互物全部来自岛数据（[route] summit / summit_radius / summit_requires）
    if (m_world && m_world->IslandLoaded() && m_mode == GameMode::OnFoot && !m_mapOpen) {
        const IslandDesc& desc = m_world->Desc();
        if (m_world->Interactables().CheckSummit(m_player.Pose(), desc.summit.x, desc.summit.z, desc.summitRadius,
                                                 desc.summitRequires)) {
            LogInfo("[B-11] 登顶：岛 %u 山顶判定通过（半径 %.1f m，必经 %zu 个）", desc.id, desc.summitRadius,
                    desc.summitRequires.size());
        }
    }

    // 3.6) P2 V-12：第一关流程状态机推进——交互物状态（石灯/岩石/石块）+ 登顶判定 + 是否在船上，
    //      决定当前阶段；阶段变化补一条 ObjectiveChanged（并入 m_worldEvents → 横幅/音效）。
    //      开图时冻结（与玩法冻结同口径），漫游态已在上方提前 return。
    if (!m_mapOpen) {
        const bool onBoatNow = (m_mode == GameMode::Sailing) ||
                               (m_mode == GameMode::Transition && m_transTo == GameMode::Sailing);
        const bool summitReached =
            (m_world && m_world->IslandLoaded()) && m_world->Interactables().SummitReached();
        const bool stageChanged = m_flow.Update(deltaSeconds, summitReached, onBoatNow);
        m_flow.DrainEvents(m_worldEvents);

        // P2 V-15：登顶那一刻进入结算演出（环绕运镜 → 金色横幅 + 结算面板 → 按 E 关闭 → 回到可控）。
        //          阶段机保持原样（Cleared），结算结束后的「上船 → 乘船离岛」仍由 GameFlow 判定。
        if (stageChanged && m_flow.Stage() == FlowStage::Cleared && !m_resultEntered) {
            m_resultEntered = true;
            m_cine = CineKind::Result;
            m_cineSeconds = 0.0f;
            m_player.Stop();
            m_boat.Stop();
            m_heroAnim.NotifyCleared();   // P1.5 H-07：登顶欢呼（停在末帧等环绕运镜走完）
            LogInfo("[V-15] 登顶结算开始：环绕 %.2f s → 面板（用时 %.2f s / 收集 %u / %u / 石灯 %s）",
                    kResultOrbitSeconds, m_flow.Elapsed(), CollectedCount(), CollectibleTotal(),
                    LanternLit() ? "已点亮" : "未点亮");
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

    // 目标（P2 V-12/V-13）：由 GameFlow 当前阶段给出——罗盘菱形 / 屏外箭头 / 海图目标共用同一个点，
    //   阶段切换即换目标（点亮石灯 → 岩石 → 石块 → 山顶 → 码头）；未加载岛时退回船位兜底
    float objX = 0.0f, objZ = 0.0f;
    if (m_flow.Inited()) {
        m_flow.Objective(objX, objZ);
    } else {
        objX = m_boat.Pose().x;
        objZ = m_boat.Pose().z;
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
    // P2 V-17 可选：进度脏了才落盘，且按 kSaveFlushInterval 节流（连按 E 推块不会每帧写文件）
    if (m_saveDirty) {
        m_saveFlushTimer += deltaSeconds;
        if (m_saveFlushTimer >= kSaveFlushInterval) {
            WriteSave();
            m_saveDirty = false;
            m_saveFlushTimer = 0.0f;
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

// ── P2 V-17 可选：save.ini 落盘（写的是可推导的进度状态，不含相机/画面）──────────────
void GameSession::WriteSave() const {
    if (!m_world || !m_world->IslandLoaded()) return;

    const InteractableSystem& sys = m_world->Interactables();
    float sx = 0.0f, sz = 0.0f;
    const bool hasSave = sys.LastSavePoint(sx, sz);

    std::string text;
    text.reserve(1024);
    text += "; 风之屿（第一关）存档 —— P2 V-17 可选落盘存档；删掉本文件即从头开始\n";
    char buf[192];
    // 版本 2（环岛全环）：FlowStage 枚举与交互物表变了（新增两盏存档灯），旧版存档不再兼容
    std::snprintf(buf, sizeof(buf), "version=2\nisland=%d\nstage=%d\nelapsed=%.2f\n", m_activeIsland,
                  static_cast<int>(m_flow.Stage()), m_flow.Elapsed());
    text += buf;
    std::snprintf(buf, sizeof(buf), "save.has=%d\nsave.x=%.3f\nsave.z=%.3f\n", hasSave ? 1 : 0,
                  hasSave ? sx : m_spawnX, hasSave ? sz : m_spawnZ);
    text += buf;
    std::snprintf(buf, sizeof(buf), "interact.count=%zu\n", sys.Count());
    text += buf;
    for (size_t i = 0; i < sys.Count(); ++i) {
        const uint16_t idx = static_cast<uint16_t>(i);
        std::snprintf(buf, sizeof(buf), "interact.%zu.state=%d\ninteract.%zu.push=%.3f\n", i,
                      static_cast<int>(sys.State(idx)), i, sys.PushProgress(idx));
        text += buf;
    }
    const std::vector<uint8_t>& mask = m_world->CollectedMask();
    std::snprintf(buf, sizeof(buf), "collect.count=%zu\n", mask.size());
    text += buf;
    for (size_t i = 0; i < mask.size(); ++i) {
        std::snprintf(buf, sizeof(buf), "collect.%zu=%d\n", i, mask[i] ? 1 : 0);
        text += buf;
    }

    // 先写临时文件再改名：进程中途被杀不会留下半个存档
    const std::string path = SaveFilePath();
    const std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            LogInfo("[V-17] 存档写入失败（打不开 %s，errno=%d）", tmp.c_str(), errno);
            return;
        }
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!out) {
            LogInfo("[V-17] 存档写入失败（%s）", tmp.c_str());
            return;
        }
    }
    std::remove(path.c_str());
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        LogInfo("[V-17] 存档改名失败（%s）", path.c_str());
        return;
    }
    LogInfo("[V-17] 已落盘存档：%s（阶段 %s，交互物 %zu，收集 %u / %zu）", path.c_str(), m_flow.StageName(), sys.Count(),
            m_world->CollectedCount(), m_world->CollectibleCount());
}

bool GameSession::TryLoadSave(const Terrain& terrain) {
    if (!m_world || !m_world->IslandLoaded()) return false;
    std::vector<std::pair<std::string, std::string>> kv;
    ReadSaveKeyValues(SaveFilePath(), kv);
    if (kv.empty()) {
        LogInfo("[V-17] 无存档（%s）：从头开始", SaveFilePath().c_str());
        return false;
    }
    if (SaveInt(kv, "version", 0) != 2) {
        LogInfo("[V-17] 存档版本不符（version=%d，期望 2）：忽略并从头开始", SaveInt(kv, "version", 0));
        return false;
    }
    const int island = SaveInt(kv, "island", 0);
    if (island != m_activeIsland) {
        LogInfo("[V-17] 存档属于岛 %d、当前岛 %d：忽略并从头开始", island, m_activeIsland);
        return false;
    }

    InteractableSystem& sys = m_world->Interactables();

    // 收集物：数量以存档为准，按当前岛的点位重排（多出来的当未拾取）
    const int collectCount = SaveInt(kv, "collect.count", 0);
    std::vector<uint8_t> mask(collectCount > 0 ? static_cast<size_t>(collectCount) : 0u, 0);
    for (int i = 0; i < collectCount; ++i) {
        mask[static_cast<size_t>(i)] = (SaveInt(kv, "collect." + std::to_string(i), 0) != 0) ? 1u : 0u;
    }
    m_world->RestoreCollectedMask(mask);

    // 交互物：数量以当前岛为准（存档里多出的忽略），状态直落、推块行程对齐、不发事件
    const int interactCount = SaveInt(kv, "interact.count", 0);
    const size_t n = (interactCount > 0) ? std::min(static_cast<size_t>(interactCount), sys.Count()) : 0u;
    for (size_t i = 0; i < n; ++i) {
        int st = SaveInt(kv, "interact." + std::to_string(i) + ".state", 1);
        st = (st < 0) ? 0 : ((st > 2) ? 2 : st);
        const float push = SaveFloat(kv, "interact." + std::to_string(i) + ".push", 0.0f);
        sys.RestoreState(static_cast<uint16_t>(i), static_cast<InteractState>(st), push);
    }

    // 存档点（灯位）。没有存档点就走出生点，与 R 的兜底一致
    if (SaveInt(kv, "save.has", 0) != 0) {
        m_saveX = SaveFloat(kv, "save.x", m_spawnX);
        m_saveZ = SaveFloat(kv, "save.z", m_spawnZ);
        sys.SetSavePoint(m_saveX, m_saveZ);
    }

    // 流程阶段与用时：直接落到存档那一刻（读档不刷「目标已更新」横幅）
    const int lastStage = static_cast<int>(kFlowStageCount) - 1;
    int stage = SaveInt(kv, "stage", 0);
    stage = (stage < 0) ? 0 : ((stage > lastStage) ? lastStage : stage);
    m_flow.RestoreSnapshot(static_cast<FlowStage>(stage), SaveFloat(kv, "elapsed", 0.0f));
    // 已通关的存档：结算演出不重放（否则一读档就进环绕 + 面板）
    if (stage >= static_cast<int>(FlowStage::Cleared)) m_resultEntered = true;

    // 角色站回存档点：与 R / 落水重生共用同一套坐标解析（灯位避让、船回出生水域、模式归位）
    ResetToSavePoint(terrain, "读取存档");

    LogInfo("[V-17] 读档完成：岛 %d 阶段 %s 用时 %.2f s 收集 %u / %zu 存档点 (%.1f, %.1f)", m_activeIsland,
            m_flow.StageName(), m_flow.Elapsed(), m_world->CollectedCount(), m_world->CollectibleCount(), m_saveX,
            m_saveZ);
    return true;
}

void GameSession::ResetToSavePoint(const Terrain& terrain, const char* cause) {
    // P1 V-11 + G13 + P2 V-17：存档点坐标只有一份（`m_saveX/Z` ↔ `InteractableSystem`），
    //   R 与落水重生共用 ResolveSaveStandPos 解析：
    //     · 灯已点亮 → 灯位权威，写进 m_saveX/Z；
    //     · 灯未点亮 → 出生点权威，写回交互系统（SetSavePoint）。
    //   站位点：存档点与石灯重合时朝岛心偏 kLanternStandOffset 避让灯体；出生存档点原样落地。
    float tx = m_saveX, tz = m_saveZ;
    bool usedLantern = false;
    if (m_world) {
        float cx = 0.0f, cz = 0.0f;
        if (m_world->IslandLoaded()) {
            cx = m_world->Desc().center.x;
            cz = m_world->Desc().center.z;
        }
        const SaveStandPos stand = ResolveSaveStandPos(m_world->Interactables(), m_saveX, m_saveZ, cx, cz);
        m_saveX = stand.saveX;
        m_saveZ = stand.saveZ;
        tx = stand.standX;
        tz = stand.standZ;
        usedLantern = stand.fromLantern;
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
    LogInfo("[A-07] 存档点复位（%s / %s）：角色 (%.1f, %.1f) 船 (%.1f, %.1f) mode=OnFoot", cause,
            usedLantern ? "石灯存档点" : "出生存档点", tx, tz, m_boatSpawnX, m_boatSpawnZ);
}

// ── P2 V-17：落水 / 越界 / 掉出世界 —— 进入短表现（角色下沉 + 镜头轻晃），结束后回存档点 ──
void GameSession::BeginFallRespawn(FallReason reason) {
    m_respawnReason = reason;
    m_cine = CineKind::Respawn;
    m_cineSeconds = 0.0f;
    m_player.Stop();
    m_boat.Stop();
    const PlayerPose& pp = m_player.Pose();
    LogInfo("[V-17] %s：角色 (%.1f, y=%.2f, %.1f) → %.2f s 下沉/镜头轻晃后回当前存档点",
            FallReasonName(reason), pp.x, pp.y, pp.z, kFallRespawnSeconds);
}

// ── P2 V-19：整关重开（结算面板 R / 通关后 R）──
//   世界进度（交互物状态 + 推块行程 + 收集 + 海图迷雾/地标）→ 流程状态机 → 角色/船/存档点/相机 →
//   演出状态全部回到刚启动；不重建地形/植被/道具/海图底图。收集物可视由 Renderer 消费边沿后 Reset()。
void GameSession::RestartLevel(const Terrain& terrain) {
    if (m_world && m_world->IslandLoaded()) m_world->ResetLevel();

    // P2 V-17 可选：整关重开等于「从头开始」——删掉落盘存档，否则下次启动又会被读回来
    if (std::remove(SaveFilePath().c_str()) == 0) {
        LogInfo("[V-17] 整关重开：已删除落盘存档（%s）", SaveFilePath().c_str());
    }
    m_saveDirty = false;
    m_saveFlushTimer = 0.0f;

    m_flow.Reset();
    m_saveX = m_spawnX;
    m_saveZ = m_spawnZ;
    m_player.TeleportTo(m_spawnX, m_spawnZ, terrain);
    if (m_world && m_world->IslandLoaded()) {
        m_player.FaceToward(m_world->Desc().center.x, m_world->Desc().center.z);
    } else {
        m_player.FaceToward(0.0f, 0.0f);
    }
    m_boat.PlaceAt(m_boatSpawnX, m_boatSpawnZ, terrain);

    m_mode = GameMode::OnFoot;
    m_transTo = GameMode::OnFoot;
    m_transTimer = 0.0f;
    m_mapOpen = false;
    m_roam = false;
    m_rejectCooldown = 0.0f;
    m_teleported = true;    // 作废 TAA 历史
    m_sceneReset = true;    // 相机回到角色背后（随后由开场运镜接管）
    m_levelRestart = true;  // Renderer 复位收集物可视

    // 演出状态复位：开场（Intro）由 GameFlow 重新驱动，结算面板/环绕/收束全部清空
    m_cine = CineKind::None;
    m_cineSeconds = 0.0f;
    m_cineReturnSeconds = 0.0f;
    m_resultEntered = false;
    m_fall.Reset();                 // P2 V-17：落水判定与豁免清零
    m_respawnReason = FallReason::None;
    m_worldEvents.clear();
    m_revealInit = false;
    m_lastRevealX = 0.0f;
    m_lastRevealZ = 0.0f;

    LogInfo("[V-19] 关卡重开：角色回出生点 (%.1f, %.1f)，船回 (%.1f, %.1f)，流程回 INTRO，收集/交互/海图已清零",
            m_spawnX, m_spawnZ, m_boatSpawnX, m_boatSpawnZ);
}

// ── P0.5：漫游镜头状态（Tab 开关；玩法冻结，相机由 Renderer → Camera::EnterRoamFromFollow 接管） ──
bool GameSession::CanToggleRoam() const {
    // V-41：开场运镜 / 登顶结算演出期间忽略 Tab（演出进行中不切自由相机）
    return !m_mapOpen && !CineBusy() && (m_mode == GameMode::OnFoot || m_mode == GameMode::Sailing);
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

// ── P2 V-15：结算面板数据（收集数 / 总数 / 石灯状态，全部取自世界运行时，不另存一份） ──
uint32_t GameSession::CollectedCount() const {
    return m_world ? m_world->CollectedCount() : 0;
}

uint32_t GameSession::CollectibleTotal() const {
    return m_world ? static_cast<uint32_t>(m_world->CollectibleCount()) : 0;
}

bool GameSession::LanternLit() const {
    if (!m_world) return false;
    const InteractableSystem& sys = m_world->Interactables();
    for (size_t i = 0; i < sys.Count(); ++i) {
        const uint16_t idx = static_cast<uint16_t>(i);
        if (sys.Desc(idx).kind != InteractKind::Light) continue;
        if (sys.State(idx) == InteractState::Done) return true;
    }
    return false;
}

}  // namespace si
