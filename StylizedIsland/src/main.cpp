// ─────────────────────────────────────────────────────────────
// StylizedIsland（风之屿）— 入口
// 原生 Win32 + D3D12，零第三方依赖；M0 里程碑：窗口 / 交换链 / 清屏 / HUD。
// ─────────────────────────────────────────────────────────────

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "audio/Audio.h"
#include "core/Log.h"
#include "core/Timer.h"
#include "core/Window.h"
#include "gameplay/GameFlow.h"
#include "gameplay/GameInput.h"
#include "gameplay/HeroAnim.h"
#include "gameplay/PlayerController.h"
#include "gameplay/Slime.h"
#include "render/Renderer.h"
#include "scene/Props.h"
#include "scene/Terrain.h"
#include "world/WorldRuntime.h"

namespace {

// 启动参数里的 --island N（缺省 1）：--dump-world / --flow-sim 的离线分支共用
uint32_t ParseIslandArg() {
    uint32_t islandId = 1;
    const wchar_t* p = std::wcsstr(GetCommandLineW(), L"--island");
    if (p != nullptr) {
        islandId = static_cast<uint32_t>(std::wcstoul(p + 8, nullptr, 10));
        if (islandId == 0) islandId = 1;
    }
    return islandId;
}

// 命令行里是否出现某开关（与 ParseLaunchConfig 里的 has 同口径，供 main 内联使用）
bool HasFlag(const wchar_t* flag) { return std::wcsstr(GetCommandLineW(), flag) != nullptr; }

// 解析 M8+ 启动开关（A-01）：--demo-nav / --demo-ui / --island=N / --style=N / --start=boat
// 未带这些参数时全部走默认值，画面与 M7 一致。
si::GameLaunchConfig ParseLaunchConfig() {
    si::GameLaunchConfig cfg;
    const std::wstring cmd = GetCommandLineW();
    auto has = [&](const wchar_t* flag) { return cmd.find(flag) != std::wstring::npos; };

    if (has(L"--demo-nav")) cfg.demoNav = true;
    if (has(L"--demo-ui")) cfg.demoUi = true;
    if (has(L"--start=boat")) cfg.startOnBoat = true;

    // --island=N / --style=N：取 N（简单宽字符解析，不引命令行库）
    auto parseIntAfter = [&](const wchar_t* flag) -> int {
        const size_t pos = cmd.find(flag);
        if (pos == std::wstring::npos) return -1;
        const wchar_t* p = cmd.c_str() + pos + wcslen(flag);
        int v = 0;
        while (*p >= L'0' && *p <= L'9') { v = v * 10 + (*p - L'0'); ++p; }
        return v;
    };
    const int island = parseIntAfter(L"--island=");
    if (island >= 1) cfg.island = island;
    const int style = parseIntAfter(L"--style=");
    if (style >= 0) cfg.style = style;

    // V-27：离线性能回归 / 截帧（默认全关）
    if (has(L"--bench")) cfg.bench = true;
    if (has(L"--bench-sweep")) cfg.benchSweep = true;
    const int benchView = parseIntAfter(L"--bench-view=");
    if (benchView >= 0) cfg.benchView = benchView;
    const int benchFrames = parseIntAfter(L"--bench-frames=");
    if (benchFrames > 0) cfg.benchFrames = benchFrames;
    const int benchWarmup = parseIntAfter(L"--bench-warmup=");
    if (benchWarmup >= 0) cfg.benchWarmup = benchWarmup;
    const int benchVsync = parseIntAfter(L"--bench-vsync=");
    if (benchVsync >= 0) cfg.benchVsync = benchVsync;

    // 分辨率适配复测：--resize=1280x720（也接受 1024x768 这类 4:3），只改初始客户区大小
    const std::wstring resizeFlag = L"--resize=";
    const size_t rpos = cmd.find(resizeFlag);
    if (rpos != std::wstring::npos) {
        const wchar_t* p = cmd.c_str() + rpos + resizeFlag.size();
        int w = 0;
        int h = 0;
        while (*p >= L'0' && *p <= L'9') { w = w * 10 + (*p - L'0'); ++p; }
        if (*p == L'x' || *p == L'X') ++p;
        while (*p >= L'0' && *p <= L'9') { h = h * 10 + (*p - L'0'); ++p; }
        if (w >= 640 && w <= 7680 && h >= 480 && h <= 4320) {
            cfg.windowWidth = w;
            cfg.windowHeight = h;
        }
    }
    return cfg;
}

// QPC 计时器：只用于测量 CPU 帧提交耗时
struct Stopwatch {
    LARGE_INTEGER freq{};
    Stopwatch() { QueryPerformanceFrequency(&freq); }
    double NowMs() const {
        LARGE_INTEGER c;
        QueryPerformanceCounter(&c);
        return static_cast<double>(c.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
    }
};

// UTF-8 → UTF-16，保证中文错误信息正常显示（MessageBoxW）
std::wstring Utf8ToWide(const char* text) {
    if (!text) return L"";
    const int len = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), len);
    return out;
}

// 资源目录：与 Renderer::ResolveAssetRoot 同规则（优先 exe 同级 assets/，其次工作目录）
std::wstring AssetRoot() {
    wchar_t exePath[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (len > 0) {
        const std::filesystem::path candidate = std::filesystem::path(exePath).parent_path() / L"assets";
        if (std::filesystem::exists(candidate)) return candidate.wstring();
    }
    return L"assets";
}

// P1.5 H-04：--hero-check —— 只读 hero.sihero 做格式/统计自检（无窗口、无 GPU）
bool RunHeroCheck() {
    si::Props props;
    const std::wstring path = AssetRoot() + L"/hero.sihero";
    const bool ok = props.LoadHero(path);
    if (!ok) {
        // 具体失败原因已由 LoadHero 打印（路径/长度/常量不一致）
        si::LogError("--hero-check 失败：资产读不出或与着色器常量不一致");
        return false;
    }
    // 逐段核对 HeroAnim.h 的段表与文件一致（错位会让动作整体串帧）
    bool tableOk = true;
    for (size_t i = 0; i < static_cast<size_t>(si::HeroClip::Count); ++i) {
        const si::HeroClipDesc& d = si::kHeroClips[i];
        si::LogInfo("  段表 %zu：%s first=%u frames=%u loop=%d", i, d.name, d.firstFrame, d.frameCount,
                    d.loop ? 1 : 0);
        if (d.firstFrame + d.frameCount > si::kHeroFrameCount) tableOk = false;
    }
    if (!tableOk) si::LogError("--hero-check：HeroAnim.h 的段表越界（与烘焙脚本不同步）");
    si::LogInfo("--hero-check 结果：v=%u f=%u %s", props.HeroAnimVertexCount(), props.HeroAnimFrameCount(),
                tableOk ? "OK" : "段表不一致");
    return tableOk;
}

// P1.5 H-06：--anim-sim —— 离线跑动画状态机时间线（Idle→Walk→Run→交互→欢呼→驾船隐藏）
bool RunAnimSim() {
    constexpr float kDt = 1.0f / 60.0f;
    bool ok = true;
    auto check = [&](bool cond, const char* what) {
        if (!cond) {
            ok = false;
            si::LogError("--anim-sim 断言失败：%s", what);
        }
    };
    // 每个 tick 都验证帧号合法（越界会读到别的段的帧 → 动作诡异但不崩溃）
    auto frameOk = [](const si::HeroAnimPose& p) {
        const float v[6] = {p.anim0.x, p.anim0.y, p.anim0.w, p.anim1.x, p.anim0.z, p.anim1.y};
        for (int i = 0; i < 6; ++i) {
            if (!(v[i] >= 0.0f) || v[i] > static_cast<float>(si::kHeroFrameCount - 1) + 0.001f) return false;
        }
        return true;
    };

    si::HeroAnim anim;
    anim.Reset();
    si::PlayerPose pose{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, true, false};

    auto tick = [&](float seconds, float speed, bool onFoot) {
        pose.speed = speed;
        const int steps = static_cast<int>(seconds / kDt);
        for (int i = 0; i < steps; ++i) {
            anim.Update(kDt, pose, onFoot);
            if (!frameOk(anim.Pose())) check(false, "帧号越界");
        }
    };

    // 1) 静止 1 s → Idle
    tick(1.0f, 0.0f, true);
    check(std::string(anim.BaseClipName()) == "Idle", "静止应播 Idle");
    check(anim.Pose().anim0.x >= 0.0f && anim.Pose().anim0.x <= 12.0f, "Idle 帧应在 0..12");

    // 2) 走 1 s（2 m/s）→ Walking_A（13..25）
    tick(1.0f, 2.0f, true);
    check(std::string(anim.BaseClipName()) == "Walking_A", "低速应播 Walking_A");
    check(anim.Pose().anim0.x >= 13.0f && anim.Pose().anim0.x <= 25.0f, "Walk 帧应在 13..25");

    // 3) 跑 1 s（7 m/s）→ Running_A（26..35）
    tick(1.0f, 7.0f, true);
    check(std::string(anim.BaseClipName()) == "Running_A", "高速应播 Running_A");
    check(anim.Pose().anim0.x >= 26.0f && anim.Pose().anim0.x <= 35.0f, "Run 帧应在 26..35");

    // 4) 击碎岩石 → Chop（B 层 53..66），1.5 s 后自动混出
    anim.NotifyInteract("BREAK");
    tick(0.1f, 0.0f, true);
    check(anim.OneShotActive(), "Chop 应处于激活");
    check(std::string(anim.OneShotName()) == "1H_Melee_Attack_Chop", "BREAK 应播 Chop");
    check(anim.Pose().anim0.w >= 53.0f && anim.Pose().anim0.w <= 66.0f, "Chop 帧应在 53..66");
    tick(2.0f, 0.0f, true);
    check(!anim.OneShotActive() && anim.OneShotWeight() <= 0.0001f, "Chop 播完应回到基础循环");

    // 5) 点亮石灯（非 BREAK）→ Interact（36..52）
    anim.NotifyInteract("LIGHT");
    tick(0.05f, 0.0f, true);
    check(std::string(anim.OneShotName()) == "Interact", "LIGHT 应播 Interact");
    check(anim.Pose().anim0.w >= 36.0f && anim.Pose().anim0.w <= 52.0f, "Interact 帧应在 36..52");
    tick(2.0f, 0.0f, true);

    // 6) 通关 → Cheer（67..87），播完停在末帧保持到 3.2 s 后再混出
    anim.NotifyCleared();
    tick(2.5f, 0.0f, true);
    check(std::string(anim.OneShotName()) == "Cheer", "通关应播 Cheer");
    check(anim.OneShotWeight() > 0.99f, "Cheer 保持段权重应为 1");
    check(anim.Pose().anim0.w >= 67.0f && anim.Pose().anim0.w <= 87.0f, "Cheer 帧应在 67..87");
    tick(3.0f, 0.0f, true);
    check(!anim.OneShotActive(), "Cheer 保持结束应混出");

    // 7) 驾船 → 隐藏并复位待机
    tick(0.5f, 0.0f, false);
    check(anim.Hidden(), "驾船应隐藏角色");
    check(anim.Pose().anim1.z <= 0.0001f, "隐藏时不应残留一次性动作权重");

    // 8) 批次1跳跃：起跳 Jump_Start（88..95）→ 滞空 Jump_Idle（96..108）→ 落地 Jump_Land（109..117）→ 回 Idle
    //   注意：切换段会走 kFadeState 交叉淡入，新剪辑帧号在 B 层 anim0.w（旧剪辑在 anim0.x），
    //   所以帧区间断言统一读 anim0.w（无论 mix 是否到 1，无一次性动作时它恒 = 新基础段当前帧）。
    anim.Reset();
    tick(0.3f, 0.0f, true);   // 预热到 Idle
    check(std::string(anim.BaseClipName()) == "Idle", "跳跃用例前置应回 Idle");
    pose.onGround = false;    // 离地边沿（起跳）
    tick(0.1f, 0.0f, true);
    check(std::string(anim.BaseClipName()) == "Jump_Start", "起跳应播 Jump_Start");
    check(anim.Pose().anim0.w >= 88.0f && anim.Pose().anim0.w <= 95.0f, "Jump_Start 帧应在 88..95");
    tick(0.8f, 0.0f, true);   // Rise 播完（0.583 s）→ 滞空循环
    check(std::string(anim.BaseClipName()) == "Jump_Idle", "滞空应播 Jump_Idle");
    check(anim.Pose().anim0.w >= 96.0f && anim.Pose().anim0.w <= 108.0f, "Jump_Idle 帧应在 96..108");
    pose.onGround = true;     // 落地边沿
    tick(0.1f, 0.0f, true);
    check(std::string(anim.BaseClipName()) == "Jump_Land", "落地应播 Jump_Land");
    check(anim.Pose().anim0.w >= 109.0f && anim.Pose().anim0.w <= 117.0f, "Jump_Land 帧应在 109..117");
    tick(0.8f, 0.0f, true);   // Land 播完（0.667 s）→ 回 Idle
    check(std::string(anim.BaseClipName()) == "Idle", "落地播完应回 Idle");

    si::LogInfo("--anim-sim 结束：%s", ok ? "全部断言通过" : "存在失败项");
    return ok;
}

// ─────────────────────────────────────────────────────────────
// 批次2 复测：--auto-walk —— 在真实游戏进程里自动走一遍主线（向 Input 注入合成键鼠，经
//   Input → GameSession → PlayerController / FallGuard → Renderer 全链），核对「主线是否还有踩空」。
//   路线（island_01.ini）：出生 → 石灯[E] → 岩石隘口[E] → 断桥跳（上台 A → 跨缺口 → 台 B）→
//   石块[E×4 入槽] → 山顶鸟居（触发 Cleared）。行走用 1 m 网格 BFS 寻路 + 拉直（QuerySurface 口径：
//   可走 / 不涉水 / 0.25 m 步进台阶 ≤ 0.45 m / 不撞交互物与跳台侧壁）；断桥两跳为固定参数脚本。
//   判定：非跳跃离地 = 踩空候选；FallGuard 重生；卡住超限 = 失败。全部写进 island.log。
// ─────────────────────────────────────────────────────────────
class AutoWalk {
public:
    // 在 PumpMessages 之后、renderer.Frame 之前调用（合成的键鼠进本帧的 Input）
    void Tick(si::Input& input, si::Renderer& renderer, float dt) {
        if (m_phase == Phase::Done || m_phase == Phase::Failed) {
            if (!m_released) {   // 收尾：松开所有合成按键（玩家可立即接管）
                input.OnKeyUp('W');
                input.OnKeyUp(VK_SHIFT);
                input.OnKeyUp('E');
                input.OnKeyUp(VK_SPACE);
                m_released = true;
            }
            return;
        }

        m_dt = dt;
        m_elapsed += dt;
        m_timer += dt;
        m_eCooldown -= dt;
        m_jumpGuard -= dt;
        m_logTimer -= dt;

        // 单帧边沿：上一帧按下的 E / Space 本帧抬起；移动键先松开（SteerDirection 按需重按）
        if (m_eDown) { input.OnKeyUp('E'); m_eDown = false; }
        if (m_spaceDown) { input.OnKeyUp(VK_SPACE); m_spaceDown = false; }
        input.OnKeyUp('W');
        input.OnKeyUp(VK_SHIFT);

        const si::GameSession& gs = renderer.Session();
        const si::PlayerPose& pp = gs.Player().Pose();
        const si::WorldRuntime& world = renderer.WorldRef();
        const si::FlowStage stage = gs.Flow().Stage();

        // FallGuard 落水 / 越界重生（真游戏逻辑触发）
        if (gs.RespawnActive() && !m_respawnSeen) {
            m_respawnSeen = true;
            ++m_respawns;
            si::LogInfo("[AUTO-WALK] FallGuard 触发（落水/越界重生）@(%.2f, %.2f) 阶段=%s", pp.x, pp.z,
                        si::FlowStageName(stage));
        } else if (!gs.RespawnActive()) {
            m_respawnSeen = false;
        }

        // 非跳跃离地 = 踩空候选（我们按 Space 的 0.45 s 窗口内不算）
        if (m_prevOnGround && !pp.onGround && m_jumpGuard <= 0.0f) {
            ++m_falls;
            si::LogInfo("[AUTO-WALK] 非跳跃离地（踩空候选）@(%.2f, %.2f, %.2f) 阶段=%s", pp.x, pp.y, pp.z,
                        si::FlowStageName(stage));
        }
        m_prevOnGround = pp.onGround;

        if (m_logTimer <= 0.0f) {
            m_logTimer = 3.0f;
            si::LogInfo("[AUTO-WALK] t=%.1f s phase=%s pos=(%.1f, %.1f, %.1f) stage=%s", m_elapsed, PhaseName(m_phase),
                        pp.x, pp.y, pp.z, si::FlowStageName(stage));
        }
        if (m_elapsed > 720.0f) { Fail("总超时 720 s"); return; }

        switch (m_phase) {
        case Phase::WaitIntro:
            if (!gs.IntroActive()) {
                si::LogInfo("[AUTO-WALK] 开场结束 → 主线五门链行走开始（当前门：%s）",
                            gs.Flow().CurrentGateId().c_str());
                StartNextGate(renderer);
            }
            break;

        case Phase::MoveToInteract:
            if (FollowPath(input, renderer)) SetPhase(Phase::DoInteract);
            break;

        case Phase::DoInteract: {
            // 门链：当前门不再是本目标（Done → 门推进 / 进 TO_SUMMIT）= 本门完成
            const bool done = (stage != si::FlowStage::Gates) || (gs.Flow().CurrentGateId() != m_targetGateId);
            if (done) {
                si::LogInfo("[AUTO-WALK] 门完成：%s（%s）@(%.1f, %.1f) stage=%s → 下一门：%s", m_targetGateId.c_str(),
                            si::InteractKindToPrompt(m_targetKind), pp.x, pp.z, si::FlowStageName(stage),
                            stage == si::FlowStage::Gates ? gs.Flow().CurrentGateId().c_str() : "TO_SUMMIT");
                if (m_targetKind == si::InteractKind::Break) {
                    StartBridge(renderer);   // 西脊断桥两连跳（脚本化）
                } else if (m_targetGateId == "1_lantern_03") {
                    StartPadChain(renderer, "1_trial_a", false);   // 批次9：石灯3 → 石阶试炼 3 连跳 → 推块门
                } else if (m_targetKind == si::InteractKind::Push) {
                    StartPadChain(renderer, "1_trial_b", true);    // 批次9：推块入槽 → 风见台 3 连跳 → 收齐收集物 → 登顶
                } else {
                    StartNextGate(renderer);
                }
                break;
            }
            if (m_targetKind == si::InteractKind::Push) {
                // 批次7：推块每档前移 1.6 m——边走边追到石块后方 1.35 m（推动轴后方），贴近再按 E
                const si::InteractableSystem& sys = world.Interactables();
                const si::InteractableDesc* item = nullptr;
                uint16_t itemIdx = 0;
                for (size_t i = 0; i < world.Desc().interactables.size(); ++i) {
                    if (world.Desc().interactables[i].id == m_targetGateId) {
                        item = &world.Desc().interactables[i];
                        itemIdx = static_cast<uint16_t>(i);
                        break;
                    }
                }
                float bx = pp.x, bz = pp.z;
                if (item && item->hasTarget) {
                    float ux = item->targetX - item->x, uz = item->targetZ - item->z;
                    const float ul = std::sqrt(ux * ux + uz * uz);
                    if (ul > 1e-3f) { ux /= ul; uz /= ul; }
                    if (!sys.PushWorldPos(itemIdx, bx, bz)) { bx = item->x; bz = item->z; }
                    const float sx = bx - ux * 1.35f, sz = bz - uz * 1.35f;
                    const float ddx = sx - pp.x, ddz = sz - pp.z;
                    if (ddx * ddx + ddz * ddz > 0.36f) {
                        SteerDirection(input, renderer, ddx, ddz, false);   // 追站位
                    }
                }
                TryPressInteract(input, gs);
            } else {
                TryPressInteract(input, gs);
            }
            if (m_timer > 12.0f) Fail("交互超时（提示未出现 / 未触发）");
            break;
        }

        case Phase::MoveToBridge:
            if (FollowPath(input, renderer)) {
                si::LogInfo("[AUTO-WALK] 到达断桥集结位 @(%.2f, %.2f) → 面向北起跳上桥 A", pp.x, pp.z);
                SetPhase(Phase::BridgeStage);
            }
            break;

        case Phase::BridgeStage:
            // 步行（批次7 移速 5.04 m/s）朝正北走，z ≤ 94.9 起跳（预测落点 z≈92.3 在 A 台面内）
            SteerDirection(input, renderer, 0.0f, -1.0f, false);
            if (pp.onGround && pp.z <= 94.9f) {
                PressJump(input);
                si::LogInfo("[AUTO-WALK] 断桥：起跳上台 A @(%.2f, %.2f, %.2f)", pp.x, pp.y, pp.z);
                SetPhase(Phase::BridgeAirA);
            }
            if (m_timer > 10.0f) Fail("走向桥 A 起跳点超时");
            break;

        case Phase::BridgeAirA:
            SteerDirection(input, renderer, 0.0f, -1.0f, false);
            if (pp.onGround) {
                const si::SurfaceInfo s = world.QuerySurface(pp.x, pp.z);
                if (s.kind == si::SurfaceKind::Bridge && std::fabs(s.height - m_padATop) < 0.4f) {
                    si::LogInfo("[AUTO-WALK] 断桥：落在桥 A 台顶 @(%.2f, %.2f, %.2f)", pp.x, pp.y, pp.z);
                    SetPhase(Phase::BridgeOnA);
                } else {
                    si::LogInfo("[AUTO-WALK] 断桥：上台 A 失手 @(%.2f, %.2f) kind=%d h=%.2f", pp.x, pp.z,
                                static_cast<int>(s.kind), s.height);
                    Fail("断桥：上台 A 跳跃失手");
                }
            }
            if (m_timer > 5.0f) Fail("上台 A 跳跃后未落地");
            break;

        case Phase::BridgeOnA:
            // 台面上冲刺（批次7 移速 7.68 m/s），z ≤ 92.2 起跳跨 1.9 m 缺口（预测落点 z≈88.3 在 B 台面内）
            SteerDirection(input, renderer, 0.0f, -1.0f, true);
            if (pp.onGround && pp.z <= 92.2f) {
                PressJump(input);
                si::LogInfo("[AUTO-WALK] 断桥：冲刺起跳跨缺口 @(%.2f, %.2f, %.2f)", pp.x, pp.y, pp.z);
                SetPhase(Phase::BridgeAirB);
            }
            if (m_timer > 8.0f) Fail("桥 A 台面助跑超时");
            break;

        case Phase::BridgeAirB:
            SteerDirection(input, renderer, 0.0f, -1.0f, true);
            if (pp.onGround) {
                const si::SurfaceInfo s = world.QuerySurface(pp.x, pp.z);
                if (s.kind == si::SurfaceKind::Bridge && std::fabs(s.height - m_padBTop) < 0.4f) {
                    si::LogInfo("[AUTO-WALK] 断桥：落在桥 B 台顶 @(%.2f, %.2f, %.2f) → 继续下一门", pp.x, pp.y, pp.z);
                    StartNextGate(renderer);
                } else {
                    si::LogInfo("[AUTO-WALK] 断桥：跨缺口失手 @(%.2f, %.2f) kind=%d h=%.2f", pp.x, pp.z,
                                static_cast<int>(s.kind), s.height);
                    Fail("断桥：跨缺口跳跃失手");
                }
            }
            if (m_timer > 5.0f) Fail("跨缺口跳跃后未落地");
            break;

        case Phase::PadApproach:
            if (FollowPath(input, renderer)) {
                si::LogInfo("[AUTO-WALK] 到达连跳集结位 @(%.2f, %.2f) → 连跳 %zu 块石台", pp.x, pp.z,
                            m_padChain.size());
                m_padIdx = 0;
                m_padAir = false;
                SetPhase(Phase::PadJump);
            }
            break;

        case Phase::PadJump: {
            if (m_padIdx >= m_padChain.size()) { SetPhase(Phase::PadExit); break; }
            const si::JumpPadDesc& pad = m_padChain[m_padIdx];
            const bool first = (m_padIdx == 0);
            SteerDirection(input, renderer, pad.pos.x - pp.x, pad.pos.z - pp.z, !first);
            if (!m_padAir) {
                // 第一块：从地面步行跳上（同断桥脚本口径）；后续：从上一块石台冲刺跳——
                //   按台顶高差解抛物线（v0=7.27 / g=22 / 冲刺 7.68 m/s）求「落到目标台心」的起跳 z，
                //   上坡跳晚起、下坡跳早起，避免飞过头或差半步。
                float trigZ = pad.pos.z + pad.halfZ + 1.42f;
                if (!first) {
                    const float dTop = pad.topY - m_padChain[m_padIdx - 1].topY;
                    const float disc = std::max(0.0f, 7.27f * 7.27f - 44.0f * dTop);
                    const float travel = 7.68f * (7.27f + std::sqrt(disc)) / 22.0f;
                    trigZ = pad.pos.z + travel;
                }
                if (pp.onGround && pp.z <= trigZ) {
                    PressJump(input);
                    m_padAir = true;
                    si::LogInfo("[AUTO-WALK] 连跳：%s起跳 → %s @(%.2f, %.2f, %.2f)", first ? "步行" : "冲刺",
                                pad.id.c_str(), pp.x, pp.y, pp.z);
                }
                if (m_timer > 6.0f) Fail("连跳助跑超时");
            } else if (pp.onGround) {
                const si::SurfaceInfo s = world.QuerySurface(pp.x, pp.z);
                // 石阶跳台在 QuerySurface 里报 Stair（kind=1）；桥面报 Bridge
                if ((s.kind == si::SurfaceKind::Bridge || s.kind == si::SurfaceKind::Stair) &&
                    std::fabs(s.height - pad.topY) < 0.4f) {
                    si::LogInfo("[AUTO-WALK] 连跳：落在 %s 台顶 @(%.2f, %.2f, %.2f)", pad.id.c_str(), pp.x, pp.y,
                                pp.z);
                    m_padAir = false;
                    ++m_padIdx;
                    m_timer = 0.0f;
                    if (m_padIdx >= m_padChain.size()) SetPhase(Phase::PadExit);
                } else {
                    si::LogInfo("[AUTO-WALK] 连跳失手：%s 落点 @(%.2f, %.2f) kind=%d h=%.2f（台顶 %.2f）",
                                pad.id.c_str(), pp.x, pp.z, static_cast<int>(s.kind), s.height, pad.topY);
                    Fail("连跳石台失手");
                }
            }
            if (m_phase == Phase::PadJump && m_timer > 5.0f) Fail("连跳落地超时");
            break;
        }

        case Phase::PadExit: {
            // 从最后一块石台走跳离开：朝下一段主线方向（A → 推块门；B → 山顶鸟居）
            const si::WorldRuntime& w = world;
            float ex = -2.0f - pp.x, ez = -14.0f - pp.z;
            if (!m_chainThenCollect) {
                for (const si::InteractableDesc& q : w.Desc().interactables) {
                    if (q.id == "1_block_01") { ex = q.x - pp.x; ez = q.z - pp.z; break; }
                }
            }
            SteerDirection(input, renderer, ex, ez, false);
            if (pp.onGround && !m_padAir) {
                PressJump(input);
                m_padAir = true;
            }
            if (m_padAir && pp.onGround && m_timer > 0.15f) {
                m_padAir = false;
                if (m_chainThenCollect) StartCollectAll(renderer);
                else StartNextGate(renderer);
            }
            if (m_timer > 5.0f) Fail("离开跳台超时");
            break;
        }

        case Phase::CollectAll: {
            const si::IslandDesc& d = world.Desc();
            if (m_collectIdx >= d.collectibles.size()) {
                StartMoveToSummit(renderer);
                break;
            }
            if (world.IsCollected(static_cast<uint16_t>(m_collectIdx))) {
                ++m_collectIdx;
                m_collectInit = false;
                break;
            }
            if (!m_collectInit) {
                const si::CollectibleDesc& c = d.collectibles[m_collectIdx];
                if (!BeginMoveTo(renderer, c.pos.x, c.pos.z, c.name.c_str())) break;
                m_collectInit = true;
            }
            const bool arrived = FollowPath(input, renderer);
            if (world.IsCollected(static_cast<uint16_t>(m_collectIdx)) || arrived) {
                if (!world.IsCollected(static_cast<uint16_t>(m_collectIdx))) {
                    si::LogWarn("[AUTO-WALK] 到达收集点但未拾取：%s", d.collectibles[m_collectIdx].id.c_str());
                } else {
                    si::LogInfo("[AUTO-WALK] 收集完成：%s（%u / %zu）", d.collectibles[m_collectIdx].id.c_str(),
                                world.CollectedCount(), world.CollectibleCount());
                }
                ++m_collectIdx;
                m_collectInit = false;
                m_timer = 0.0f;
            }
            if (m_timer > 45.0f) Fail("收集物行走超时");
            break;
        }

        case Phase::MoveToSummit: {
            if (stage == si::FlowStage::Cleared) {
                m_phase = Phase::Done;
                si::LogInfo("── [AUTO-WALK] 主线走完：启动神祠装置 → 登顶成功（stage=CLEARED）用时 %.1f s；踩空候选 %d 次 / "
                            "FallGuard 重生 %d 次 / 卡住 %d 次 ──",
                            m_elapsed, m_falls, m_respawns, m_stuck);
                break;
            }
            // 批次33：到达装置旁后停步按 E 启动神祠装置（未交互装置不会结束游戏）
            int altarIdx = -1;
            for (size_t i = 0; i < world.Desc().interactables.size(); ++i) {
                if (world.Desc().interactables[i].kind == si::InteractKind::Altar) {
                    altarIdx = static_cast<int>(i);
                    break;
                }
            }
            const bool altarPending = altarIdx >= 0 &&
                world.Interactables().State(static_cast<uint16_t>(altarIdx)) != si::InteractState::Done;
            FollowPath(input, renderer);
            if (altarPending) TryPressInteract(input, gs);
            if (m_timer > 120.0f) Fail("登顶行走超时");
            break;
        }

        default:
            break;
        }
    }

private:
    struct Pt { float x = 0.0f; float z = 0.0f; };

    enum class Phase {
        WaitIntro = 0, MoveToInteract, DoInteract, MoveToBridge, BridgeStage, BridgeAirA, BridgeOnA,
        BridgeAirB, PadApproach, PadJump, PadExit, CollectAll, MoveToSummit, Done, Failed,
    };

    static const char* PhaseName(Phase p) {
        switch (p) {
        case Phase::WaitIntro: return "WaitIntro";
        case Phase::MoveToInteract: return "MoveToInteract";
        case Phase::DoInteract: return "DoInteract";
        case Phase::MoveToBridge: return "MoveToBridge";
        case Phase::BridgeStage: return "BridgeStage";
        case Phase::BridgeAirA: return "BridgeAirA";
        case Phase::BridgeOnA: return "BridgeOnA";
        case Phase::BridgeAirB: return "BridgeAirB";
        case Phase::PadApproach: return "PadApproach";
        case Phase::PadJump: return "PadJump";
        case Phase::PadExit: return "PadExit";
        case Phase::CollectAll: return "CollectAll";
        case Phase::MoveToSummit: return "MoveToSummit";
        case Phase::Done: return "Done";
        default: return "Failed";
        }
    }

    void SetPhase(Phase p) {
        m_phase = p;
        m_timer = 0.0f;
        m_checkTimer = 0.0f;
        m_checkInit = false;
        m_stuck = 0;
    }

    void Fail(const char* why) {
        m_phase = Phase::Failed;
        si::LogError("── [AUTO-WALK] 失败：%s（t=%.1f s，踩空候选 %d / 重生 %d）──", why, m_elapsed, m_falls, m_respawns);
    }

    // 可行走格：可走（坡度/水深）且不涉水、在陆地上、离交互物 / 跳台侧壁有 0.55 m 净空
    static bool Passable(const si::WorldRuntime& w, float x, float z) {
        const si::SurfaceInfo s = w.QuerySurface(x, z);
        if (!s.walkable || s.depth > 0.0f || s.height < 0.2f) return false;
        if (w.CollidesInteractable(x, z, 0.55f)) return false;
        return true;
    }

    // 直线可走：0.25 m 步进，沿途可走不涉水、相邻采样高差 ≤ 台阶高度（挡住悬崖/台缘/跳台侧壁）、不撞交互物
    static bool SegmentClear(const si::WorldRuntime& w, float ax, float az, float bx, float bz) {
        const float dx = bx - ax, dz = bz - az;
        const float len = std::sqrt(dx * dx + dz * dz);
        const int steps = (len > 1e-3f) ? std::max(1, static_cast<int>(std::ceil(len / 0.25f))) : 1;
        si::SurfaceInfo prev = w.QuerySurface(ax, az);
        if (!prev.walkable || prev.depth > 0.0f || prev.height < 0.2f) return false;
        for (int k = 1; k <= steps; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(steps);
            const float x = ax + dx * t, z = az + dz * t;
            const si::SurfaceInfo s = w.QuerySurface(x, z);
            if (!s.walkable || s.depth > 0.0f || s.height < 0.2f) return false;
            // 批次9：上台阶 ≤0.45 m；允许从石台/矮台缘向下迈出 ≤0.75 m（走下连跳石台继续赶路；不跨悬崖）
            if (s.height - prev.height > si::kStepHeight) return false;
            if (prev.height - s.height > 0.75f) return false;
            if (w.CollidesInteractable(x, z, 0.40f)) return false;
            // 跳台侧壁（地面口径：高差 > 台阶高度才算墙，脚点用它进入本采样点之前的高度）
            if (w.CollidesJumpPad(x, z, prev.height, si::kStepHeight)) return false;
            prev = s;
        }
        return true;
    }

    // 1 m 网格 BFS（8 邻接，不穿墙角；边做 SegmentClear 采样校验）+ 拉直 → m_path
    bool BuildPath(const si::WorldRuntime& w, float sx, float sz, float gx, float gz) {
        const si::IslandDesc& d = w.Desc();
        constexpr float kCell = 1.0f;
        const float half = d.worldSize * 0.5f;
        const float ox = d.center.x - half;
        const float oz = d.center.z - half;
        const int nAll = std::max(16, static_cast<int>(d.worldSize / kCell));

        constexpr float kMargin = 26.0f;
        const int ix0 = std::clamp(static_cast<int>(std::floor((std::min(sx, gx) - kMargin - ox) / kCell)), 0, nAll - 1);
        const int ix1 = std::clamp(static_cast<int>(std::floor((std::max(sx, gx) + kMargin - ox) / kCell)), 0, nAll - 1);
        const int iz0 = std::clamp(static_cast<int>(std::floor((std::min(sz, gz) - kMargin - oz) / kCell)), 0, nAll - 1);
        const int iz1 = std::clamp(static_cast<int>(std::floor((std::max(sz, gz) + kMargin - oz) / kCell)), 0, nAll - 1);
        const int nx = ix1 - ix0 + 1;
        const int nz = iz1 - iz0 + 1;
        if (nx < 3 || nz < 3) return false;
        auto cxAt = [&](int ix) { return ox + (static_cast<float>(ix) + 0.5f) * kCell; };
        auto czAt = [&](int iz) { return oz + (static_cast<float>(iz) + 0.5f) * kCell; };

        const size_t total = static_cast<size_t>(nx) * static_cast<size_t>(nz);
        std::vector<uint8_t> walk(total, 0);
        for (int iz = iz0; iz <= iz1; ++iz) {
            for (int ix = ix0; ix <= ix1; ++ix) {
                walk[static_cast<size_t>(iz - iz0) * static_cast<size_t>(nx) + static_cast<size_t>(ix - ix0)] =
                    Passable(w, cxAt(ix), czAt(iz)) ? uint8_t{1} : uint8_t{0};
            }
        }

        auto nearestCell = [&](float x, float z, float maxR) -> int {
            const int ax0 = static_cast<int>(std::floor((x - ox) / kCell));
            const int az0 = static_cast<int>(std::floor((z - oz) / kCell));
            const int rc = static_cast<int>(std::ceil(maxR / kCell));
            int best = -1;
            float bestD = maxR + 1e-3f;
            for (int dz = -rc; dz <= rc; ++dz) {
                for (int dx = -rc; dx <= rc; ++dx) {
                    const int ix = ax0 + dx, iz = az0 + dz;
                    if (ix < ix0 || ix > ix1 || iz < iz0 || iz > iz1) continue;
                    const size_t idx = static_cast<size_t>(iz - iz0) * static_cast<size_t>(nx) + static_cast<size_t>(ix - ix0);
                    if (walk[idx] == 0) continue;
                    const float ddx = cxAt(ix) - x, ddz = czAt(iz) - z;
                    const float dd = std::sqrt(ddx * ddx + ddz * ddz);
                    if (dd <= maxR && dd < bestD) { bestD = dd; best = static_cast<int>(idx); }
                }
            }
            return best;
        };
        const int sCell = nearestCell(sx, sz, 6.0f);
        const int gCell = nearestCell(gx, gz, 3.0f);
        if (sCell < 0 || gCell < 0) {
            si::LogWarn("[AUTO-WALK] BFS 起点/终点附近没有可走格（%d / %d）", sCell, gCell);
            return false;
        }

        std::vector<int> parent(total, -1);
        std::vector<int> queue;
        queue.reserve(total);
        queue.push_back(sCell);
        parent[static_cast<size_t>(sCell)] = sCell;
        static const int kDirs[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
        for (size_t head = 0; head < queue.size() && parent[static_cast<size_t>(gCell)] < 0; ++head) {
            const int cur = queue[head];
            const int cx = cur % nx;
            const int cz = cur / nx;
            const float x0 = cxAt(ix0 + cx);
            const float z0 = czAt(iz0 + cz);
            for (const auto& dir : kDirs) {
                const int ax = cx + dir[0];
                const int az = cz + dir[1];
                if (ax < 0 || az < 0 || ax >= nx || az >= nz) continue;
                const int ai = az * nx + ax;
                if (walk[static_cast<size_t>(ai)] == 0 || parent[static_cast<size_t>(ai)] >= 0) continue;
                if (dir[0] != 0 && dir[1] != 0 &&
                    (walk[static_cast<size_t>(cz) * static_cast<size_t>(nx) + static_cast<size_t>(ax)] == 0 ||
                     walk[static_cast<size_t>(az) * static_cast<size_t>(nx) + static_cast<size_t>(cx)] == 0)) {
                    continue;   // 斜向不穿墙角
                }
                if (!SegmentClear(w, x0, z0, cxAt(ix0 + ax), czAt(iz0 + az))) continue;
                parent[static_cast<size_t>(ai)] = cur;
                queue.push_back(ai);
            }
        }
        if (parent[static_cast<size_t>(gCell)] < 0) {
            // 诊断：可达域里离终点最近的格（判断是被哪段断开的）
            float bestD = 1e9f;
            float bx = gx, bz = gz;
            for (int c : queue) {
                const float cxw = cxAt(ix0 + (c % nx));
                const float czw = czAt(iz0 + (c / nx));
                const float ddx = cxw - gx, ddz = czw - gz;
                const float dd = ddx * ddx + ddz * ddz;
                if (dd < bestD) { bestD = dd; bx = cxw; bz = czw; }
            }
            si::LogWarn("[AUTO-WALK] BFS 无路径：(%.1f, %.1f) → (%.1f, %.1f)；可达 %zu 格，最近可达格 (%.1f, %.1f) 距终点 %.1f m",
                        sx, sz, gx, gz, queue.size(), bx, bz, std::sqrt(bestD));
            return false;
        }

        std::vector<Pt> raw;
        for (int c = gCell;; c = parent[static_cast<size_t>(c)]) {
            raw.push_back(Pt{cxAt(ix0 + (c % nx)), czAt(iz0 + (c / nx))});
            if (c == sCell) break;
        }
        std::reverse(raw.begin(), raw.end());

        // 拉直：以「玩家真实位置」为起点做可见性跳跃（不能从 BFS 起始格心起算——格心可能离玩家
        //   好几米，直接连到远处节点会从障碍物（如推块槽位里的石块）中间穿过去 → 角色顶住走不动）
        std::vector<Pt> nodes;
        nodes.reserve(raw.size() + 1);
        nodes.push_back(Pt{sx, sz});
        nodes.insert(nodes.end(), raw.begin(), raw.end());
        std::vector<Pt> pulled;
        size_t curIdx = 0;
        while (curIdx + 1 < nodes.size()) {
            size_t farIdx = curIdx + 1;   // 注意：far 是 Windows 头里的宏（winnt.h），不能作变量名
            for (size_t j = nodes.size() - 1; j > curIdx + 1; --j) {
                if (SegmentClear(w, nodes[curIdx].x, nodes[curIdx].z, nodes[j].x, nodes[j].z)) { farIdx = j; break; }
            }
            pulled.push_back(nodes[farIdx]);
            curIdx = farIdx;
        }
        if (pulled.empty()) pulled = raw;
        m_path = std::move(pulled);
        return true;
    }

    bool BeginMoveTo(const si::Renderer& renderer, float gx, float gz, const char* what) {
        const si::PlayerPose& pp = renderer.Session().Player().Pose();
        if (!BuildPath(renderer.WorldRef(), pp.x, pp.z, gx, gz)) {
            si::LogError("[AUTO-WALK] BFS 寻路失败：%s (%.1f, %.1f) ← (%.1f, %.1f)", what, gx, gz, pp.x, pp.z);
            Fail("BFS 寻路失败");
            return false;
        }
        m_pathIdx = 0;
        m_goalX = gx;
        m_goalZ = gz;
        m_goalName = what;
        si::LogInfo("[AUTO-WALK] 目标=%s (%.1f, %.1f)：路径 %zu 节点，末点 (%.1f, %.1f)", what, gx, gz, m_path.size(),
                    m_path.back().x, m_path.back().z);
        return true;
    }

    // 环岛门链：前往 GameFlow 当前门（按 id 在岛数据里找交互物）；门链走完（TO_SUMMIT）则直奔山顶
    void StartNextGate(const si::Renderer& renderer) {
        const si::GameSession& gs = renderer.Session();
        if (gs.Flow().Stage() != si::FlowStage::Gates) {
            StartMoveToSummit(renderer);
            return;
        }
        const std::string gateId = gs.Flow().CurrentGateId();
        const si::WorldRuntime& world = renderer.WorldRef();
        const si::PlayerPose& pp = gs.Player().Pose();
        const si::InteractableDesc* item = nullptr;
        for (const si::InteractableDesc& it : world.Desc().interactables) {
            if (it.id == gateId) { item = &it; break; }
        }
        if (item == nullptr) {
            const std::string why = "门链目标不在岛数据里：" + gateId;
            Fail(why.c_str());
            return;
        }
        const si::InteractKind kind = item->kind;

        // 站位：交互半径内 1.9 m、面向交互物；推块站在「起点 → 槽位」延长线后方（推得动且被跟随）
        float dirX = 0.0f, dirZ = 0.0f;   // 交互物 → 站位
        if (kind == si::InteractKind::Push && item->hasTarget) {
            const float tx = item->targetX - item->x, tz = item->targetZ - item->z;
            const float len = std::sqrt(tx * tx + tz * tz);
            if (len > 1e-3f) { dirX = -tx / len; dirZ = -tz / len; }
        }
        if (dirX == 0.0f && dirZ == 0.0f) {
            const float dx = pp.x - item->x, dz = pp.z - item->z;
            const float len = std::sqrt(dx * dx + dz * dz);
            if (len > 1e-3f) { dirX = dx / len; dirZ = dz / len; }
        }
        const float gx = item->x + dirX * 1.9f;
        const float gz = item->z + dirZ * 1.9f;
        m_targetKind = kind;
        m_targetGateId = gateId;
        if (!BeginMoveTo(renderer, gx, gz, gateId.c_str())) return;
        SetPhase(Phase::MoveToInteract);
    }

    void StartBridge(const si::Renderer& renderer) {
        const si::IslandDesc& d = renderer.WorldRef().Desc();
        const si::JumpPadDesc* a = nullptr;
        const si::JumpPadDesc* b = nullptr;
        for (const si::JumpPadDesc& p : d.jumpPads) {
            if (p.kind != "deck") continue;
            if (a == nullptr || p.pos.z > a->pos.z) { b = a; a = &p; }
            else if (b == nullptr || p.pos.z > b->pos.z) { b = &p; }
        }
        if (a == nullptr || b == nullptr) { Fail("岛数据缺断桥平台（kind=deck）"); return; }
        m_padATop = a->topY;
        m_padBTop = b->topY;
        const float gx = a->pos.x;
        const float gz = a->pos.z + a->halfZ + 2.0f;
        if (!BeginMoveTo(renderer, gx, gz, "断桥集结位")) return;
        SetPhase(Phase::MoveToBridge);
    }

    // 批次9：主线连跳石台脚本（"1_trial_a" 石阶试炼 / "1_trial_b" 风见台）——按 z 由北向南顺序 3 连跳
    void StartPadChain(si::Renderer& renderer, const char* idPrefix, bool thenCollect) {
        const si::IslandDesc& d = renderer.WorldRef().Desc();
        m_padChain.clear();
        for (const si::JumpPadDesc& p : d.jumpPads) {
            if (p.kind == "step" && p.id.rfind(idPrefix, 0) == 0) m_padChain.push_back(p);
        }
        std::sort(m_padChain.begin(), m_padChain.end(),
                  [](const si::JumpPadDesc& a, const si::JumpPadDesc& b) { return a.pos.z > b.pos.z; });
        if (m_padChain.empty()) { Fail("岛数据缺连跳石台（step）"); return; }
        m_chainThenCollect = thenCollect;
        const si::JumpPadDesc& first = m_padChain.front();
        const float gx = first.pos.x;
        const float gz = first.pos.z + first.halfZ + 2.0f;
        if (!BeginMoveTo(renderer, gx, gz, thenCollect ? "风见台连跳集结位" : "石阶试炼连跳集结位")) return;
        SetPhase(Phase::PadApproach);
    }

    void StartCollectAll(si::Renderer& renderer) {
        si::LogInfo("[AUTO-WALK] 连跳完成 → 核对收集物（当前 %u / %zu）", renderer.WorldRef().CollectedCount(),
                    renderer.WorldRef().CollectibleCount());
        m_collectIdx = 0;
        m_collectInit = false;
        SetPhase(Phase::CollectAll);
    }

    void StartMoveToSummit(const si::Renderer& renderer) {
        const si::IslandDesc& d = renderer.WorldRef().Desc();
        // 批次33：登顶必须先与山顶神祠装置交互——走到装置旁 1.9 m 按 E，而不是走到 summit 标记就结束
        const si::InteractableDesc* altar = nullptr;
        for (const si::InteractableDesc& it : d.interactables) {
            if (it.kind == si::InteractKind::Altar) {
                altar = &it;
                break;
            }
        }
        if (altar != nullptr) {
            const si::PlayerPose& pp = renderer.Session().Player().Pose();
            float dx = pp.x - altar->x, dz = pp.z - altar->z;
            const float len = std::sqrt(dx * dx + dz * dz);
            if (len > 1e-3f) {
                dx /= len;
                dz /= len;
            } else {
                dx = 0.0f;
                dz = 1.0f;
            }
            m_targetKind = si::InteractKind::Altar;
            m_targetGateId = altar->id;
            if (!BeginMoveTo(renderer, altar->x + dx * 1.9f, altar->z + dz * 1.9f, altar->id.c_str())) return;
        } else {
            if (!BeginMoveTo(renderer, d.summit.x, d.summit.z, "山顶鸟居")) return;
        }
        SetPhase(Phase::MoveToSummit);
    }

    // 转向目标方向并按住 W；返回是否到达（调用方用 FollowPath 的到达判定）
    void SteerDirection(si::Input& input, const si::Renderer& renderer, float dirX, float dirZ, bool sprint) {
        const float len = std::sqrt(dirX * dirX + dirZ * dirZ);
        if (len > 1e-4f) {
            const float wantYaw = std::atan2(dirX / len, dirZ / len);
            const float cur = renderer.Session().Nav().viewYaw;
            float delta = wantYaw - cur;
            while (delta > 3.14159265f) delta -= 6.28318530f;
            while (delta < -3.14159265f) delta += 6.28318530f;
            // 相机鼠标灵敏度 0.0032 rad/px（Camera.cpp kFollowYawPerPixel）；单帧钳 ±190 px（< 相机 ±200）
            input.OnMouseDelta(std::clamp(delta / 0.0032f, -190.0f, 190.0f), 0.0f);
        }
        input.OnKeyDown('W');
        if (sprint) input.OnKeyDown(VK_SHIFT);
    }

    void PressJump(si::Input& input) {
        input.OnKeyDown(VK_SPACE);
        m_spaceDown = true;
        m_jumpGuard = 0.45f;
    }

    void TryPressInteract(si::Input& input, const si::GameSession& gs) {
        if (m_eCooldown > 0.0f) return;
        const si::NavState& nav = gs.Nav();
        if (!nav.hasPrompt || nav.promptKey == nullptr) return;
        if (std::string(nav.promptKey) != si::InteractKindToPrompt(m_targetKind)) return;
        input.OnKeyDown('E');
        m_eDown = true;
        m_eCooldown = 0.45f;
    }

    // 沿 m_path 行走：到节点 0.6 m 内算到达；每 0.6 s 位移不足 0.2 m 记一次受阻（原地跳试探，8 次判失败）
    bool FollowPath(si::Input& input, si::Renderer& renderer) {
        const si::PlayerPose& pp = renderer.Session().Player().Pose();
        while (m_pathIdx < m_path.size()) {
            const float dx = m_path[m_pathIdx].x - pp.x, dz = m_path[m_pathIdx].z - pp.z;
            if (dx * dx + dz * dz > 0.36f) break;
            // 只有「从当前位置能直线走到下一节点」才跳过本节点——否则会在拐点附近抄近路撞上障碍
            //   （实机复测踩坑：推块槽位旁拐点被提前判到达 → 直接朝下一节点走 → 顶在石块上走不动）
            if (m_pathIdx + 1 < m_path.size() &&
                !SegmentClear(renderer.WorldRef(), pp.x, pp.z, m_path[m_pathIdx + 1].x, m_path[m_pathIdx + 1].z)) {
                break;
            }
            ++m_pathIdx;
        }
        if (m_pathIdx >= m_path.size()) return true;

        const float tx = m_path[m_pathIdx].x, tz = m_path[m_pathIdx].z;
        SteerDirection(input, renderer, tx - pp.x, tz - pp.z, false);

        m_checkTimer += m_dt;
        if (m_checkTimer >= 0.6f) {
            m_checkTimer = 0.0f;
            if (!m_checkInit) {
                m_checkInit = true;
                m_checkX = pp.x;
                m_checkZ = pp.z;
            } else {
                const float moved = std::sqrt((pp.x - m_checkX) * (pp.x - m_checkX) +
                                              (pp.z - m_checkZ) * (pp.z - m_checkZ));
                m_checkX = pp.x;
                m_checkZ = pp.z;
                if (moved < 0.2f) {
                    ++m_stuck;
                    if (m_stuck >= 2 && m_repaths < 6) {
                        // 受阻两次（原地跳也没脱困）：以当前世界状态 / 当前位置重新寻路
                        ++m_repaths;
                        si::LogInfo("[AUTO-WALK] 行走受阻 @(%.2f, %.2f) → 重新寻路（第 %d 次）", pp.x, pp.z, m_repaths);
                        if (BeginMoveTo(renderer, m_goalX, m_goalZ, m_goalName.c_str())) {
                            m_checkInit = false;
                            m_checkTimer = 0.0f;
                            m_stuck = 0;
                        }
                    } else {
                        si::LogInfo("[AUTO-WALK] 行走受阻 @(%.2f, %.2f) 目标节点(%.1f, %.1f) 第 %d 次（原地跳试探）",
                                    pp.x, pp.z, tx, tz, m_stuck);
                        PressJump(input);
                        if (m_stuck >= 8) Fail("行走受阻无法脱困");
                    }
                } else {
                    m_stuck = 0;
                }
            }
        }
        return false;
    }

    Phase m_phase = Phase::WaitIntro;
    si::InteractKind m_targetKind = si::InteractKind::None;
    std::string m_targetGateId;
    std::vector<Pt> m_path;
    size_t m_pathIdx = 0;
    float m_padATop = 0.0f;
    float m_padBTop = 0.0f;
    std::vector<si::JumpPadDesc> m_padChain;
    size_t m_padIdx = 0;
    bool m_padAir = false;
    bool m_chainThenCollect = false;
    size_t m_collectIdx = 0;
    bool m_collectInit = false;
    float m_goalX = 0.0f;
    float m_goalZ = 0.0f;
    std::string m_goalName;
    int m_repaths = 0;

    float m_dt = 0.0f;
    float m_elapsed = 0.0f;
    float m_timer = 0.0f;
    float m_eCooldown = 0.0f;
    float m_jumpGuard = 0.0f;
    float m_logTimer = 0.0f;
    float m_checkTimer = 0.0f;
    float m_checkX = 0.0f;
    float m_checkZ = 0.0f;
    bool m_checkInit = false;
    bool m_eDown = false;
    bool m_spaceDown = false;
    bool m_released = false;
    bool m_prevOnGround = true;
    bool m_respawnSeen = false;
    int m_stuck = 0;
    int m_falls = 0;
    int m_respawns = 0;
};

}  // namespace

// 关卡地形雕刻参数（与 Renderer 同一口径，批次7 起含支线/断崖）：
//   trail = [guide] 主线折线；keepNarrow = 物理阻门（Break 岩石 / Push 推块初始位，窄槽 → 门真能堵路）；
//   sideTrails = 奖励支线折线；gullies = 断崖地裂（断桥下挖）。
struct TerrainCarveInputs {
    std::vector<DirectX::XMFLOAT2> trail;
    std::vector<DirectX::XMFLOAT2> keepNarrow;
    std::vector<std::vector<DirectX::XMFLOAT2>> sideTrails;
    std::vector<si::Terrain::Gully> gullies;
    std::vector<si::Terrain::PavilionPad> pavilions;
};

static void BuildTerrainCarveInputs(const si::WorldRuntime& world, TerrainCarveInputs& in) {
    in.trail.clear();
    in.keepNarrow.clear();
    in.sideTrails.clear();
    in.gullies.clear();
    const si::IslandDesc& d = world.Desc();
    for (const si::IslandPoint& p : d.guide.path) in.trail.emplace_back(p.x, p.z);
    for (const si::InteractableDesc& it : d.interactables) {
        if (it.kind == si::InteractKind::Break || it.kind == si::InteractKind::Push) {
            in.keepNarrow.emplace_back(it.x, it.z);
        }
    }
    for (const si::SideTrailDesc& st : d.sideTrails) {
        std::vector<DirectX::XMFLOAT2> path;
        for (const si::IslandPoint& p : st.path) path.emplace_back(p.x, p.z);
        if (path.size() >= 2) in.sideTrails.push_back(std::move(path));
    }
    for (const si::GullyDesc& g : d.gullies) {
        si::Terrain::Gully out{};
        out.a = DirectX::XMFLOAT2(g.a.x, g.a.z);
        out.b = DirectX::XMFLOAT2(g.b.x, g.b.z);
        out.halfWidth = g.halfWidth;
        out.blend = g.blend;
        out.depth = g.depth;
        out.taperA = g.taperA;
        out.taperB = g.taperB;
        in.gullies.push_back(out);
    }
    in.pavilions.clear();
    for (const si::PavilionDesc& pv : d.pavilions) {
        si::Terrain::PavilionPad out{};
        out.center = DirectX::XMFLOAT2(pv.pos.x, pv.pos.z);
        out.halfW = pv.halfW;
        out.halfD = pv.halfD;
        out.yaw = pv.yaw;
        out.stairLen = pv.stairLen;
        in.pavilions.push_back(out);
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    // 系统 DPI 感知：客户区按物理像素创建，保证 1080p 内容不被拉伸
    SetProcessDPIAware();
    si::LogInit();
    si::LogInfo("=== StylizedIsland 启动（M5）===");

    // CP0（路线 B / B-01/B-02）：--dump-world 只做世界数据与海图自检，不建窗口、不建 GPU
    if (std::wcsstr(GetCommandLineW(), L"--dump-world") != nullptr) {
        // B-07：解析 --island N（默认 1），多岛原型验证
        const uint32_t islandId = ParseIslandArg();

        si::WorldRuntime world;
        // 先加载岛 ini 拿 seed，再用该 seed 建 CPU 地形（多岛不同 seed → 不同地形）
        const bool loadedIni = world.LoadIsland(islandId);
        const uint32_t seed = loadedIni ? world.Desc().seed : 20261224u;
        si::Terrain terrain;
        TerrainCarveInputs carve;
        if (loadedIni) BuildTerrainCarveInputs(world, carve);
        terrain.Generate(seed, carve.trail, carve.keepNarrow, carve.sideTrails, carve.gullies, carve.pavilions);
        const bool ok = loadedIni && world.BuildIslandCpu(&terrain);
        bool routeOk = true;
        if (ok) {
            world.DumpWorld();

            // B-05 自检：用 FindWalkableSpawn 扫描 dock 附近的干燥沙滩 spawn 候选
            float sx = 0.0f, sz = 0.0f;
            if (world.FindWalkableSpawn(sx, sz)) {
                const si::SurfaceInfo s = world.QuerySurface(sx, sz);
                si::LogInfo("B-05 沙滩 spawn 候选: (%.1f, %.1f)  height=%.2f  depth=%.2f（对照 ini spawn (%.1f, %.1f)）",
                            sx, sz, s.height, s.depth, world.Desc().spawn.x, world.Desc().spawn.z);
                // 校验 ini spawn 是否已被沙滩候选更新（P2 V-19 起 spawn 允许为了取景后撤，仅提示差值）
                const auto& d = world.Desc();
                const float spawnGap = std::hypot(d.spawn.x - sx, d.spawn.z - sz);
                si::LogInfo("B-05 ini spawn (%.1f, %.1f) 与沙滩候选相差 %.1f m（ini 为准；取景需要时可后撤出生点）",
                            d.spawn.x, d.spawn.z, spawnGap);
            } else {
                si::LogWarn("B-05 未找到 dock 附近的干燥沙滩 spawn");
            }

            // B-06：--verify-route 关卡校验（若命令行带此开关）
            if (std::wcsstr(GetCommandLineW(), L"--verify-route") != nullptr) {
                routeOk = world.VerifyRoute();
            }

            // B-02 离线验收：把底图导出为 BMP（按岛 id 命名）
            wchar_t baseName[32];
            swprintf(baseName, 32, L"island_%02u", islandId);
            const std::wstring dir = si::WorldRuntime::IslandPath(islandId).substr(0, si::WorldRuntime::IslandPath(islandId).find_last_of(L"\\/") + 1);
            world.Baker().SavePreviewBmp(dir + baseName + std::wstring(L"_map.bmp"));
            world.Baker().SaveLandMaskBmp(dir + baseName + std::wstring(L"_landmask.bmp"));   // 灰度陆掩码（白=陆）
        }
        const int code = (ok && routeOk) ? 0 : 1;
        si::LogInfo("--dump-world 结束，code=%d", code);
        si::LogShutdown();
        return code;
    }

    // P2 V-12：--flow-sim 只跑 GameFlow 七阶段离线全链（无窗口、无 GPU；与 --dump-world 同一条数据加载路径）
    if (std::wcsstr(GetCommandLineW(), L"--flow-sim") != nullptr) {
        const uint32_t islandId = ParseIslandArg();
        si::WorldRuntime world;
        const bool loadedIni = world.LoadIsland(islandId);
        const uint32_t seed = loadedIni ? world.Desc().seed : 20261224u;
        si::Terrain terrain;
        TerrainCarveInputs carve;
        if (loadedIni) BuildTerrainCarveInputs(world, carve);
        terrain.Generate(seed, carve.trail, carve.keepNarrow, carve.sideTrails, carve.gullies, carve.pavilions);
        const bool ok = loadedIni && world.BuildIslandCpu(&terrain);
        if (!ok) {
            si::LogError("--flow-sim 失败：岛 %u 加载/建岛失败", islandId);
            si::LogShutdown();
            return 1;
        }
        const bool flowOk = si::RunFlowSim(world);
        const int code = flowOk ? 0 : 1;
        si::LogInfo("--flow-sim 结束（岛 %u），code=%d", islandId, code);
        si::LogShutdown();
        return code;
    }

    // 批次32：--slime-sim 支线蓝色史莱姆与主角近战/灵珠奖励离线自检（无窗口、无 GPU；与 --flow-sim 同数据路径）
    if (std::wcsstr(GetCommandLineW(), L"--slime-sim") != nullptr) {
        const uint32_t islandId = ParseIslandArg();
        si::WorldRuntime world;
        const bool loadedIni = world.LoadIsland(islandId);
        const uint32_t seed = loadedIni ? world.Desc().seed : 20261224u;
        si::Terrain terrain;
        TerrainCarveInputs carve;
        if (loadedIni) BuildTerrainCarveInputs(world, carve);
        terrain.Generate(seed, carve.trail, carve.keepNarrow, carve.sideTrails, carve.gullies, carve.pavilions);
        if (!(loadedIni && world.BuildIslandCpu(&terrain))) {
            si::LogError("--slime-sim 失败：岛 %u 加载/建岛失败", islandId);
            si::LogShutdown();
            return 1;
        }
        bool pass = true;
        auto check = [&](bool cond, const char* name) {
            si::LogInfo("  %s  %s", cond ? "PASS" : "FAIL", name);
            if (!cond) pass = false;
        };
        si::SlimeSystem slimes;
        slimes.Init(world.Desc(), terrain);
        check(slimes.Total() == 4 && slimes.AliveCount() == 4, "数据加载：4 只蓝色史莱姆全部存活");
        bool homesOk = true;
        for (const si::SlimeUnit& u : slimes.Units()) {
            const si::SurfaceInfo s = world.QuerySurface(u.x, u.z);
            if (!s.walkable || s.height < 0.25f) homesOk = false;
        }
        check(homesOk, "落点检查：4 只史莱姆全部位于可走陆地（QuerySurface walkable）");
        check(!slimes.Units().empty() && slimes.Pearls().size() == slimes.Units().size(),
              "灵珠槽位与史莱姆一一对应");

        // 1) 背对挥砍不命中
        const si::SlimeUnit u0 = slimes.Units()[0];
        si::PlayerPose pp{};
        pp.x = u0.x;
        pp.z = u0.z + 1.5f;
        pp.y = terrain.HeightAt(pp.x, pp.z);
        pp.onGround = true;
        std::vector<si::WorldEvent> events;
        const int miss = slimes.Attack(pp.x, pp.y, pp.z, 0.0f, terrain, events);
        check(miss == 0 && slimes.Units()[0].hp == u0.maxHp, "扇形判定：背对史莱姆挥砍不命中（不扣血）");

        // 2) 面向挥砍两刀击杀（hp=2）→ 掉落灵珠
        const int hit1 = slimes.Attack(pp.x, pp.y, pp.z, 3.14159265f, terrain, events);
        check(hit1 == 1 && slimes.Units()[0].hp == 1 && slimes.Units()[0].state == si::SlimeState::Alive,
              "命中第 1 刀：扣 1 血 + 击退 + 存活");
        const int hit2 = slimes.Attack(pp.x, pp.y, pp.z, 3.14159265f, terrain, events);
        check(hit2 == 1 && slimes.Units()[0].state == si::SlimeState::Dead && slimes.AliveCount() == 3,
              "命中第 2 刀：血尽击败（存活数 4 → 3）");
        check(slimes.Pearls()[0].active, "击败掉落：灵珠生成并进入漂浮状态");
        // 灵珠吸附 + 拾取
        si::PlayerPose nearPearl = pp;
        nearPearl.x = slimes.Pearls()[0].x;
        nearPearl.z = slimes.Pearls()[0].z + 2.5f;
        nearPearl.y = terrain.HeightAt(nearPearl.x, nearPearl.z);
        for (int i = 0; i < 60; ++i) slimes.Update(0.05f, nearPearl, true, terrain, events);
        check(!slimes.Pearls()[0].active && slimes.RewardCount() == 1 && events.size() == 1 &&
                  events[0].type == si::EventType::SlimeDefeated && events[0].param == 1.0f,
              "灵珠吸附拾取：奖励计数 1 + SlimeDefeated 事件（param=1）");

        // 3) 追击：玩家进入 8 m 内史莱姆靠近；待机/追击移动后仍贴地
        const si::SlimeUnit u1 = slimes.Units()[1];
        si::PlayerPose chase{};
        chase.x = u1.x + 4.0f;
        chase.z = u1.z;
        chase.y = terrain.HeightAt(chase.x, chase.z);
        chase.onGround = true;
        const float d0 = std::hypot(u1.x - chase.x, u1.z - chase.z);
        for (int i = 0; i < 40; ++i) slimes.Update(0.05f, chase, true, terrain, events);
        const si::SlimeUnit& u1b = slimes.Units()[1];
        const float d1 = std::hypot(u1b.x - chase.x, u1b.z - chase.z);
        check(d1 < d0 - 0.5f, "追击 AI：玩家进入 8 m 内史莱姆向玩家靠近");
        check(std::fabs(u1b.y - terrain.HeightAt(u1b.x, u1b.z)) < 0.01f, "贴地：追击后仍贴合地形高度");

        // 3b) 批次33：灵珠移速加成（每颗 +25%）与集齐四灵珠解锁新外观
        check(std::fabs(slimes.MoveSpeedMultiplier() - 1.25f) < 1e-4f && !slimes.AppearanceUnlocked(),
              "灵珠移速：1 颗 → 移速倍率 ×1.25（外观未解锁）");
        for (size_t i = 1; i < slimes.Units().size(); ++i) {
            si::PlayerPose strike = pp;
            for (int k = 0; k < 40 && slimes.Units()[i].state == si::SlimeState::Alive; ++k) {
                const si::SlimeUnit& cur = slimes.Units()[i];
                strike.x = cur.x;
                strike.z = cur.z + 1.5f;
                strike.y = terrain.HeightAt(strike.x, strike.z);
                strike.onGround = true;
                slimes.Attack(strike.x, strike.y, strike.z, 3.14159265f, terrain, events);
                slimes.Update(0.05f, strike, true, terrain, events);
            }
            const si::SlimePearl& pl = slimes.Pearls()[i];
            strike.x = pl.x;
            strike.z = pl.z + 1.5f;
            strike.y = terrain.HeightAt(strike.x, strike.z);
            for (int k = 0; k < 80 && slimes.Pearls()[i].active; ++k) {
                slimes.Update(0.05f, strike, true, terrain, events);
            }
        }
        bool unlockEvt = false;
        for (const si::WorldEvent& ev : events) {
            if (ev.type == si::EventType::SlimeOutfitUnlocked) unlockEvt = true;
        }
        check(slimes.RewardCount() == 4 && slimes.AppearanceUnlocked() && unlockEvt &&
                  std::fabs(slimes.MoveSpeedMultiplier() - 2.0f) < 1e-4f,
              "集齐四灵珠：灵珠 4/4 + 解锁新外观事件 + 移速 ×2.0");

        // 4) 重开复位
        slimes.Reset(terrain);
        bool pearlsOff = true;
        for (const si::SlimePearl& p : slimes.Pearls()) pearlsOff = pearlsOff && !p.active;
        check(slimes.AliveCount() == 4 && slimes.RewardCount() == 0 && pearlsOff &&
                  !slimes.AppearanceUnlocked() && std::fabs(slimes.MoveSpeedMultiplier() - 1.0f) < 1e-4f,
              "重开复位：4 只复活回锚点、灵珠清空、奖励计数归零、移速回 ×1.0");

        si::LogInfo("── --slime-sim 结果: %s ──", pass ? "PASS" : "FAIL");
        si::LogShutdown();
        return pass ? 0 : 1;
    }

    // 批次2 修复③：--audit-falls —— 主线路踩空隐患全面排查（无窗口、无 GPU）。
    //   A. 动态行走：真实 PlayerController 沿 guide.path 折线持续按前进，记录每次「非跳跃的
    //      onGround→airborne」踩空事件，落点分类（跳台边软惩罚 / 落水 / 地形异常）；卡住 2 s
    //      无进展则向目标前跳 1.2 m（计 teleport）继续走。
    //   B. 静态落水：主线 ±6 m 带宽 0.5 m 网格，找「可走地面 → ≤2 m 落差 → 水深 > 0.65 m」
    //      的 waterEntry 隐患点（走进去 0.35 s 后被 FallGuard 送回存档点）。
    if (std::wcsstr(GetCommandLineW(), L"--audit-falls") != nullptr) {
        const uint32_t islandId = ParseIslandArg();
        si::WorldRuntime world;
        const bool loadedIni = world.LoadIsland(islandId);
        const uint32_t seed = loadedIni ? world.Desc().seed : 20261224u;
        si::Terrain terrain;
        TerrainCarveInputs carve;
        if (loadedIni) BuildTerrainCarveInputs(world, carve);
        terrain.Generate(seed, carve.trail, carve.keepNarrow, carve.sideTrails, carve.gullies, carve.pavilions);
        const bool ok = loadedIni && world.BuildIslandCpu(&terrain);
        if (!ok) {
            si::LogError("--audit-falls 失败：岛 %u 加载/建岛失败", islandId);
            si::LogShutdown();
            return 1;
        }
        const si::IslandDesc& d = world.Desc();
        std::vector<std::pair<float, float>> route;
        for (const si::IslandPoint& p : d.guide.path) route.emplace_back(p.x, p.z);
        if (route.size() < 2) {
            si::LogError("--audit-falls：guide.path 少于 2 个顶点，无从审计");
            si::LogShutdown();
            return 1;
        }

        auto distToPadEdge = [&](float x, float z) {
            float best = 1e9f;
            for (const si::JumpPadDesc& p : d.jumpPads) {
                const float dx = x - p.pos.x, dz = z - p.pos.z;
                const float c = std::cos(p.yaw), s = std::sin(p.yaw);
                const float lx = dx * c - dz * s, lz = dx * s + dz * c;
                const float ex = std::max(std::fabs(lx) - p.halfX, 0.0f);
                const float ez = std::max(std::fabs(lz) - p.halfZ, 0.0f);
                best = std::min(best, std::sqrt(ex * ex + ez * ez));
            }
            return best;
        };

        si::PlayerController pc;
        pc.Init(terrain);
        pc.SetWorld(&world);
        si::GameActions act{};
        const float dt = 1.0f / 60.0f;
        int fallEvents = 0, teleports = 0, terrainAnomalies = 0;

        auto onPad = [&](float x, float z) {
            for (const si::JumpPadDesc& p : d.jumpPads) {
                const float dx = x - p.pos.x, dz = z - p.pos.z;
                const float c = std::cos(p.yaw), s = std::sin(p.yaw);
                const float lx = dx * c - dz * s, lz = dx * s + dz * c;
                if (std::fabs(lx) <= p.halfX + 0.05f && std::fabs(lz) <= p.halfZ + 0.05f) return true;
            }
            return false;
        };

        si::LogInfo("--audit-falls A：动态行走（真实 PlayerController，%zu 段）", route.size() - 1);
        int jumpSegments = 0;
        for (size_t i = 0; i + 1 < route.size(); ++i) {
            const bool startPad = onPad(route[i].first, route[i].second);
            const bool endPad = onPad(route[i + 1].first, route[i + 1].second);
            if (startPad) {
                // 批次7/9：主线必过跳段（断桥跨地裂 / 石台连跳跨断沟）——行走必摔沟或从台缘走落，
                //   不是踩空隐患；由下面 C 的断桥断言与支线(连跳)包线断言覆盖
                ++jumpSegments;
                si::LogInfo("  [跳跃段] #%zu (%.1f, %.1f)→(%.1f, %.1f) 起点为跳台：交给 C 跳台断言验证",
                            i, route[i].first, route[i].second, route[i + 1].first, route[i + 1].second);
                continue;
            }
            // 终点在跳台上：只审计到台前 2.4 m（台缘台阶必挡步行，属跳跃段）
            const float breakDist = endPad ? 2.4f : 1.2f;
            pc.TeleportTo(route[i].first, route[i].second, terrain);
            const float tx = route[i + 1].first, tz = route[i + 1].second;
            int frames = 0;
            bool airborne = false;
            float ax = 0.0f, az = 0.0f, ay = 0.0f;
            float lastDist = 1e9f;
            int stuckFrames = 0;
            while (frames < 5400) {
                ++frames;
                float dx = tx - pc.Pose().x, dz = tz - pc.Pose().z;
                const float dist = std::sqrt(dx * dx + dz * dz);
                if (dist < breakDist) break;
                if (dist > 1e-3f) {
                    dx /= dist;
                    dz /= dist;
                    pc.SetViewYaw(std::atan2(dx, dz));
                }
                act.moveX = 0.0f;
                act.moveZ = 1.0f;
                act.sprint = false;
                act.jumpPressed = false;
                pc.Update(dt, act, terrain);
                const si::PlayerPose& pp = pc.Pose();
                if (!pp.onGround && !airborne) {
                    airborne = true;
                    ax = pp.x;
                    az = pp.z;
                    ay = pp.y;
                    ++fallEvents;
                    const float padDist = distToPadEdge(ax, az);
                    si::LogInfo("  [踩空#%d] 起点 (%.2f, %.2f) y=%.2f（段 %zu，距跳台边 %.2f m）", fallEvents, ax, az,
                                ay, i, padDist);
                }
                if (pp.onGround && airborne) {
                    airborne = false;
                    const si::SurfaceInfo s = world.QuerySurface(pp.x, pp.z);
                    const bool onPad = (s.kind == si::SurfaceKind::Stair || s.kind == si::SurfaceKind::Bridge);
                    const char* cls = onPad ? "跳台边软惩罚（预期）"
                                            : (s.depth > 0.65f ? "落水（FallGuard 会重生）" : "地形踩空（异常！）");
                    if (!onPad && s.depth <= 0.65f) ++terrainAnomalies;
                    si::LogInfo("    [落点] (%.2f, %.2f) y=%.2f kind=%d depth=%.2f 落差=%.2f → %s", pp.x, pp.z, pp.y,
                                static_cast<int>(s.kind), s.depth, ay - pp.y, cls);
                }
                // 卡住检测：2 s 无进展 → 向目标前跳 1.2 m（跳台侧壁/陡坡会挡路，前跳绕过）
                if (dist < lastDist - 0.01f) {
                    lastDist = dist;
                    stuckFrames = 0;
                } else if (++stuckFrames > 120) {
                    const float nx = pc.Pose().x + dx * 1.2f;
                    const float nz = pc.Pose().z + dz * 1.2f;
                    pc.TeleportTo(nx, nz, terrain);
                    ++teleports;
                    lastDist = 1e9f;
                    stuckFrames = 0;
                }
            }
            if (airborne) {
                const si::SurfaceInfo s = world.QuerySurface(pc.Pose().x, pc.Pose().z);
                si::LogInfo("    [悬空未落地] (%.2f, %.2f) y=%.2f depth=%.2f（段 %zu 结束时仍悬空）", pc.Pose().x,
                            pc.Pose().z, pc.Pose().y, s.depth, i);
            }
        }
        si::LogInfo("--audit-falls A 完成：%d 次踩空（其中地形异常 %d），前跳 %d 次，跳过跳跃段 %d 段", fallEvents,
                    terrainAnomalies, teleports, jumpSegments);

        // B. 静态落水扫描
        si::LogInfo("--audit-falls B：静态落水扫描（主线 ±6 m，0.5 m 网格）");
        int waterHazards = 0;
        std::vector<std::pair<float, float>> reported;
        auto farFromReported = [&](float x, float z) {
            for (const auto& r : reported) {
                const float ddx = x - r.first, ddz = z - r.second;
                if (ddx * ddx + ddz * ddz < 4.0f) return false;
            }
            return true;
        };
        for (size_t i = 0; i + 1 < route.size(); ++i) {
            const float ax = route[i].first, az = route[i].second;
            const float bx = route[i + 1].first, bz = route[i + 1].second;
            const float dx = bx - ax, dz = bz - az;
            const float len = std::sqrt(dx * dx + dz * dz);
            if (len < 1e-3f) continue;
            const float ux = dx / len, uz = dz / len;
            const float px = -uz, pz = ux;   // 垂直方向
            for (float t = 0.0f; t < len; t += 0.5f) {
                for (float off = -6.0f; off <= 6.01f; off += 0.5f) {
                    const float x = ax + ux * t + px * off;
                    const float z = az + uz * t + pz * off;
                    const si::SurfaceInfo s = world.QuerySurface(x, z);
                    if (!s.walkable || s.depth > 0.0f) continue;
                    for (int k = 0; k < 8; ++k) {
                        const float ang = 3.14159265f * 0.25f * static_cast<float>(k);
                        const float qx = x + std::sin(ang) * 0.6f;
                        const float qz = z + std::cos(ang) * 0.6f;
                        const si::SurfaceInfo s2 = world.QuerySurface(qx, qz);
                        const float drop = s.height - s2.height;
                        if (s2.depth > 0.65f && drop > 0.0f && drop <= 2.0f && farFromReported(x, z)) {
                            ++waterHazards;
                            reported.emplace_back(x, z);
                            si::LogInfo("  [落水隐患#%d] (%.2f, %.2f) h=%.2f → 0.6 m 外 depth=%.2f（落差 %.2f）",
                                        waterHazards, x, z, s.height, s2.depth, drop);
                            break;
                        }
                    }
                }
            }
        }
        si::LogInfo("--audit-falls B 完成：%d 个落水隐患点", waterHazards);

        // C. 批次2 修复⑤：跳跃冲坡回归——主线 1 m 采样里「上一米可走 → 本米不可走」的陡坡边界，
        //    从边界前一个可走采样点起跳并持续按前进（步行 / 冲刺两档），断言不会穿进地形
        //    （y 不跌破该点地表 0.25 m 以上）；修复前冲刺跳冲向 41° 陡坡会穿入山体。
        struct SteepSpot {
            float x, z, dx, dz;
        };
        std::vector<SteepSpot> steepSpots;
        for (size_t i = 0; i + 1 < route.size(); ++i) {
            const float ax = route[i].first, az = route[i].second;
            const float bx = route[i + 1].first, bz = route[i + 1].second;
            const float vx = bx - ax, vz = bz - az;
            const float len = std::sqrt(vx * vx + vz * vz);
            if (len < 1e-3f) continue;
            const float ux = vx / len, uz = vz / len;
            bool prevWalk = false;
            float px = ax, pz = az;
            prevWalk = (world.QuerySurface(ax, az).walkable && world.QuerySurface(ax, az).height > 0.2f);
            for (float t = 1.0f; t < len; t += 1.0f) {
                const float x = ax + ux * t, z = az + uz * t;
                const si::SurfaceInfo s = world.QuerySurface(x, z);
                const bool walk = (s.walkable && s.height > 0.2f);
                if (prevWalk && !walk) {
                    steepSpots.push_back({px, pz, ux, uz});
                }
                prevWalk = walk;
                px = x;
                pz = z;
            }
        }
        // 环岛全环后 guide 主线已全可走（不再有陡坡边界）：补两条历史踩坑点做回归——
        //   修复⑤ 的两个 41° 陡坡带（原主线经过处），冲刺跳冲向坡面必须被挡、不得穿地。
        steepSpots.push_back({-25.45f, 45.90f, 0.014f, -0.9999f});
        steepSpots.push_back({-20.56f, 8.59f, 0.716f, -0.698f});
        int jumpRuns = 0, jumpSinks = 0, jumpLanded = 0;
        si::LogInfo("--audit-falls C：跳跃冲坡（步行/冲刺 两档 × %zu 个主线陡坡边界）", steepSpots.size());
        for (const SteepSpot& sp : steepSpots) {
            for (int variant = 0; variant < 2; ++variant) {
                const bool sprint = (variant == 1);
                pc.TeleportTo(sp.x, sp.z, terrain);
                pc.SetViewYaw(std::atan2(sp.dx, sp.dz));
                ++jumpRuns;
                bool sank = false, landed = false;
                for (int f = 0; f < 240; ++f) {
                    act.moveX = 0.0f;
                    act.moveZ = 1.0f;
                    act.sprint = sprint;
                    act.jumpPressed = (f % 30 == 0);   // 每 0.5 s 按一次跳；仅在着地时生效
                    pc.Update(dt, act, terrain);
                    const si::PlayerPose& q = pc.Pose();
                    const si::SurfaceInfo s = world.QuerySurface(q.x, q.z);
                    if (q.y < s.height - 0.25f) {
                        ++jumpSinks;
                        sank = true;
                        si::LogInfo("  [跳坡穿地] 起点 (%.2f, %.2f) %s → 第 %d 帧穿入地形 @(%.2f, %.2f) y=%.2f 地表 %.2f",
                                    sp.x, sp.z, sprint ? "冲刺" : "步行", f, q.x, q.z, q.y, s.height);
                        break;
                    }
                    if (q.onGround) landed = true;
                }
                if (!sank && landed) ++jumpLanded;
            }
        }
        // C2. 批次7：主线断桥「必过简单跳」脚本化断言（真实 PlayerController + QuerySurface 覆盖层）：
        //     ① 步行跳上桥 A（z ≤ 94.9 起跳）→ 落在 A 顶面；② 台面冲刺跳跨 1.9 m 缺口 → 落在 B 顶面。
        //     另做支线连跳「包线」数据断言：step 台相邻缺口 1.5~4.0 m、台顶差 ≤1.05 m（冲刺跳可达）。
        int bridgePass = 0, bridgeFail = 0;
        const si::JumpPadDesc* deckA = nullptr;
        const si::JumpPadDesc* deckB = nullptr;
        for (const si::JumpPadDesc& p : d.jumpPads) {
            if (p.kind != "deck") continue;
            if (deckA == nullptr || p.pos.z > deckA->pos.z) deckA = &p;
            if (deckB == nullptr || p.pos.z < deckB->pos.z) deckB = &p;
        }
        if (deckA && deckB && deckA != deckB) {
            auto runBridge = [&](float sx, float sz, float jumpAtZ, bool sprint, const si::JumpPadDesc& expect,
                                 const char* label) {
                pc.TeleportTo(sx, sz, terrain);
                pc.SetViewYaw(std::atan2(0.0f, -1.0f));
                bool jumped = false, landedOk = false, fell = false;
                for (int f = 0; f < 420; ++f) {
                    act.moveX = 0.0f;
                    act.moveZ = 1.0f;
                    act.sprint = sprint;
                    act.jumpPressed = (!jumped && pc.Pose().onGround && pc.Pose().z <= jumpAtZ);
                    if (act.jumpPressed) jumped = true;
                    pc.Update(dt, act, terrain);
                    const si::PlayerPose& q = pc.Pose();
                    if (q.onGround) {
                        const si::SurfaceInfo s = world.QuerySurface(q.x, q.z);
                        if (s.kind == si::SurfaceKind::Bridge && std::fabs(s.height - expect.topY) < 0.35f) {
                            landedOk = true;
                            si::LogInfo("  [断桥断言] %s：落点 (%.2f, %.2f) y=%.2f（%s 顶面 %.2f）→ PASS", label,
                                        q.x, q.z, q.y, expect.id.c_str(), expect.topY);
                            break;
                        }
                        // 起跳后头几帧仍在地上（还没离地）不算失手
                        if (jumped && q.y < expect.topY - 0.6f) {
                            fell = true;
                            break;
                        }
                    }
                }
                if (landedOk) {
                    ++bridgePass;
                } else {
                    ++bridgeFail;
                    si::LogError("  [断桥断言] %s：未能落在 %s 顶面（jumped=%d fell=%d 末位置 (%.2f, %.2f, %.2f)）→ FAIL",
                                 label, expect.id.c_str(), jumped ? 1 : 0, fell ? 1 : 0, pc.Pose().x, pc.Pose().y,
                                 pc.Pose().z);
                }
            };
            runBridge(deckA->pos.x, deckA->pos.z + deckA->halfZ + 2.0f, deckA->pos.z + 2.4f, false, *deckA,
                      "步行跳上桥 A");
            runBridge(deckB->pos.x, deckA->pos.z, deckA->pos.z - 0.3f, true, *deckB, "冲刺跳跨缺口到桥 B");
        }
        // 支线连跳包线：每个 step 台找最近的另一块 step 台，检查缺口与台顶高差在冲刺跳包线内
        int sideJumps = 0, sideViolations = 0;
        for (const si::JumpPadDesc& p : d.jumpPads) {
            if (p.kind != "step") continue;
            const si::JumpPadDesc* best = nullptr;
            float bestD = 1e9f;
            for (const si::JumpPadDesc& q : d.jumpPads) {
                if (&q == &p || q.kind != "step") continue;
                const float dd = std::hypot(q.pos.x - p.pos.x, q.pos.z - p.pos.z);
                if (dd < bestD) {
                    bestD = dd;
                    best = &q;
                }
            }
            if (!best) continue;
            const float gap = bestD - std::max(p.halfX + best->halfX, p.halfZ + best->halfZ);
            const float dTop = best->topY - p.topY;
            const bool ok = (gap >= 1.5f && gap <= 4.0f && dTop <= 1.05f && dTop >= -3.0f);
            ++sideJumps;
            if (!ok) {
                ++sideViolations;
                si::LogError("  [支线跳断言] %s → %s：缺口 %.2f m / 台顶差 %+.2f m 超出包线（缺口 1.5~4.0、顶差 ≤1.05）→ FAIL",
                             p.id.c_str(), best->id.c_str(), gap, dTop);
            } else {
                si::LogInfo("  [支线跳断言] %s → %s：缺口 %.2f m / 台顶差 %+.2f m → PASS", p.id.c_str(),
                            best->id.c_str(), gap, dTop);
            }
        }
        si::LogInfo("--audit-falls C 完成：%d 次试跳，%d 次穿入地形，%d 次正常落地；断桥断言 %d 过 / %d 败；"
                    "支线连跳 %d 对 / %d 越界",
                    jumpRuns, jumpSinks, jumpLanded, bridgePass, bridgeFail, sideJumps, sideViolations);
        si::LogInfo("--audit-falls 结束（岛 %u）", islandId);
        si::LogShutdown();
        return 0;
    }

    // 批次2：--probe="x1,z1;x2,z2;..." —— 沿折线每 1 m 采样 QuerySurface（高度/坡度/水深/可走），
    //   供关卡摆位（断桥/跳台石阶）选点与跳距核对；无窗口、无 GPU，与 --dump-world 同一条数据加载路径。
    if (std::wcsstr(GetCommandLineW(), L"--probe=") != nullptr) {
        const uint32_t islandId = ParseIslandArg();
        si::WorldRuntime world;
        const bool loadedIni = world.LoadIsland(islandId);
        const uint32_t seed = loadedIni ? world.Desc().seed : 20261224u;
        si::Terrain terrain;
        TerrainCarveInputs carve;
        if (loadedIni) BuildTerrainCarveInputs(world, carve);
        terrain.Generate(seed, carve.trail, carve.keepNarrow, carve.sideTrails, carve.gullies, carve.pavilions);
        const bool ok = loadedIni && world.BuildIslandCpu(&terrain);
        if (!ok) {
            si::LogError("--probe 失败：岛 %u 加载/建岛失败", islandId);
            si::LogShutdown();
            return 1;
        }

        // 解析折线顶点："x1,z1;x2,z2;..."（容忍空格与引号——PowerShell 会把引号一并传进来）
        const wchar_t* p = std::wcsstr(GetCommandLineW(), L"--probe=") + 8;
        std::vector<std::pair<float, float>> pts;
        const wchar_t* q = p;
        while (*q != L'\0') {
            while (*q == L'"' || *q == L';' || *q == L'|' || *q == L' ') ++q;
            if (*q == L'\0') break;
            wchar_t* end = nullptr;
            const float x = std::wcstof(q, &end);
            float z = 0.0f;
            bool got = false;
            if (end != q && *end == L',') {
                const wchar_t* q2 = end + 1;
                z = std::wcstof(q2, &end);
                got = (end != q2);
            }
            if (!got) break;
            pts.emplace_back(x, z);
            q = end;
            while (*q == L';' || *q == L'|' || *q == L' ') ++q;
        }
        if (pts.size() < 2) {
            si::LogError("--probe 至少需要 2 个顶点（--probe=\"x1,z1;x2,z2\"）");
            si::LogShutdown();
            return 1;
        }
        si::LogInfo("--probe 折线 %zu 顶点，1 m 步进采样：idx     x      z   height  slope  depth  walk  kind",
                    pts.size());
        int idx = 0;
        auto sampleAt = [&](float x, float z) {
            const si::SurfaceInfo s = world.QuerySurface(x, z);
            const DirectX::XMFLOAT3 n = terrain.NormalAt(x, z);
            const float slope = std::acos(std::min(1.0f, std::fabs(n.y))) * 180.0f / 3.14159265f;
            si::LogInfo("  [%3d] %7.1f %7.1f  %6.2f  %5.1f  %6.2f   %d   %d", idx, x, z, s.height, slope, s.depth,
                        s.walkable ? 1 : 0, static_cast<int>(s.kind));
            ++idx;
        };
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            const float dx = pts[i + 1].first - pts[i].first;
            const float dz = pts[i + 1].second - pts[i].second;
            const float len = std::sqrt(dx * dx + dz * dz);
            const int steps = std::max(1, static_cast<int>(std::ceil(len)));
            for (int sIdx = 0; sIdx < steps; ++sIdx) {   // 折点交给下一段起点采样，避免重复
                const float t = static_cast<float>(sIdx) / static_cast<float>(steps);
                sampleAt(pts[i].first + dx * t, pts[i].second + dz * t);
            }
        }
        sampleAt(pts.back().first, pts.back().second);
        si::LogInfo("--probe 结束（岛 %u），共 %d 个采样点", islandId, idx);
        si::LogShutdown();
        return 0;
    }

    // P1.5 H-04：--hero-check 只读 assets/hero.sihero 做格式/段表自检（无窗口、无 GPU）
    if (std::wcsstr(GetCommandLineW(), L"--hero-check") != nullptr) {
        const bool ok = RunHeroCheck();
        si::LogInfo("--hero-check 结束，code=%d", ok ? 0 : 1);
        si::LogShutdown();
        return ok ? 0 : 1;
    }

    // P1.5 H-06：--anim-sim 只跑动画状态机时间线与断言（无窗口、无 GPU）
    if (std::wcsstr(GetCommandLineW(), L"--anim-sim") != nullptr) {
        const bool ok = RunAnimSim();
        si::LogInfo("--anim-sim 结束，code=%d", ok ? 0 : 1);
        si::LogShutdown();
        return ok ? 0 : 1;
    }

    // P5 V-33：--audio-check 只合成音色并核对指标（无窗口、无声卡、无 GPU）
    if (std::wcsstr(GetCommandLineW(), L"--audio-check") != nullptr) {
        si::Audio audio;
        const bool ok = audio.SelfCheck();
        si::LogInfo("--audio-check 结束，code=%d", ok ? 0 : 1);
        si::LogShutdown();
        return ok ? 0 : 1;
    }

    int exitCode = 0;
    try {
        si::Window window;
        const si::GameLaunchConfig launch = ParseLaunchConfig();
        if (!window.Create(instance, L"StylizedIsland - 风之屿 · 神社之岛（第一关）", launch.windowWidth,
                           launch.windowHeight)) {
            throw std::runtime_error("窗口创建失败");
        }

        si::Renderer renderer;
        // 路线 C：--demo-ui 假数据模式（罗盘 / 提示 / 事件横幅 / M 键海图；默认关闭、画面与 M7 一致）
        const bool demoUi = std::wcsstr(GetCommandLineW(), L"--demo-ui") != nullptr;
        renderer.SetDemoUi(demoUi);
        // A-01：注入 M8+ 启动开关（默认值下画面与 M7 一致）
        renderer.SetLaunchConfig(launch);
        // --no-hud：启动即收起左上角调试面板（录演示 / 截图用；F1 仍可随时展开）
        if (HasFlag(L"--no-hud") && renderer.HudVisible()) renderer.ToggleHud();
        renderer.Init(window.Handle(), window.ClientWidth(), window.ClientHeight());
        if (demoUi) si::LogInfo("路线 C：--demo-ui 已启用（假位姿 / 假事件驱动导航叠层；M 开关海图，Esc 关图）");

        si::Timer timer;
        timer.Start();

        si::Input& input = window.GetInput();
        Stopwatch stopwatch;
        double lastCpuMs = 0.0;

        // 批次2 复测：--auto-walk 实机自动走主线（真游戏进程 / 合成键鼠注入 Input / 真渲染）
        const bool autoWalkOn = std::wcsstr(GetCommandLineW(), L"--auto-walk") != nullptr;
        AutoWalk autoWalk;
        if (autoWalkOn) si::LogInfo("[AUTO-WALK] 已启用：实机自动走主线（石灯→岩石→断桥跳→推块→登顶）");

        // M7 设备丢失恢复演练：F9 随时手动重建一次 GPU 资源；命令行带 --test-device-lost 时
        // 启动后自动重建 3 次（每 90 帧一次），用于验证重建路径不崩溃、不泄漏、画面不残留。
        const bool autoDrill = std::wcsstr(GetCommandLineW(), L"--test-device-lost") != nullptr;
        uint64_t drillTicks = 0;
        int drillRemaining = autoDrill ? 3 : 0;
        if (autoDrill) si::LogInfo("M7 演练：--test-device-lost 已启用，将自动重建 GPU 资源 3 次");

        // 输入边沿（pressed / released / wheel）必须在消息派发【之前】清空：
        // PumpMessages 里的 WM_KEYDOWN 会写入 m_pressed，若之后才 NewFrame 会把本帧按键清掉
        // （症状：M / F1 / O / B / N / T / V / Esc 全部无反应）。所以先 NewFrame，再 PumpMessages。
        for (;;) {
            input.NewFrame();
            if (!window.PumpMessages()) break;

            // ── 全局热键 ──
            // Esc 分层：海图打开时先关图（HandleBack 返回 true 不退出），否则退出游戏
            if (input.WasPressed(VK_ESCAPE) && !renderer.HandleBack()) window.RequestQuit();
            if (input.WasPressed(VK_F1)) renderer.ToggleHud();
            if (input.WasPressed('V')) renderer.ToggleVsync();
            if (input.WasPressed('O')) renderer.ToggleOutline();
            if (input.WasPressed('B')) renderer.ToggleBloom();
            if (input.WasPressed('N')) renderer.ToggleSsao();
            if (input.WasPressed('T')) renderer.ToggleTaa();
            if (input.WasPressed(VK_F9)) renderer.DrillDeviceLost();   // 演练：手动重建一次 GPU 资源

            // ── 尺寸变化（最小化时暂停渲染，恢复后重建交换链） ──
            uint32_t newWidth = 0;
            uint32_t newHeight = 0;
            if (window.ConsumeResize(newWidth, newHeight) && !window.IsMinimized()) {
                renderer.Resize(newWidth, newHeight);
            }
            if (window.IsMinimized()) {
                Sleep(16);
                continue;
            }

            timer.Tick();

            const double submitStart = stopwatch.NowMs();
            try {
                // HUD 显示的是"上一帧"的 CPU 提交耗时（本帧尚未测完）
                si::FrameContext ctx{};
                ctx.cpuMs = lastCpuMs;
                ctx.fps = timer.Fps();
                ctx.totalSeconds = timer.TotalSeconds();
                ctx.deltaSeconds = static_cast<float>(timer.DeltaSeconds());
                ctx.input = &input;
                if (autoWalkOn) autoWalk.Tick(input, renderer, ctx.deltaSeconds);   // 批次2 复测：注入合成键鼠
                renderer.Frame(ctx);
                // V-27：bench（--bench / --bench-sweep）跑完所有组合后自动退出
                if (renderer.BenchFinished()) break;
                // 路线 C：开图期间关闭相机右键捕获，保证海图内右键删钉/左键点击拿到的是真实光标坐标
                window.SetCaptureEnabled(!renderer.WantsFreeCursor());
                // 原神式自由视角：游玩态持续捕获光标（鼠标移动直接转镜头）；海图/漫游自动释放光标
                window.SetActiveCapture(renderer.WantsMouseLook());
            } catch (const si::DeviceLostError& e) {
                si::LogWarn("设备丢失: %s，尝试恢复", e.what());
                renderer.HandleDeviceLost();
                continue;
            }
            lastCpuMs = stopwatch.NowMs() - submitStart;

            // 自动演练：每 90 帧触发一次 GPU 重建（共 3 次）
            if (drillRemaining > 0 && (++drillTicks % 90ull) == 30ull) {
                --drillRemaining;
                si::LogInfo("M7 演练：自动触发 GPU 重建（剩余 %d 次）", drillRemaining);
                renderer.DrillDeviceLost();
            }
        }

        renderer.Shutdown();
        window.Destroy();
    } catch (const std::exception& e) {
        si::LogError("致命错误: %s", e.what());
        const std::wstring wide = Utf8ToWide(e.what());
        MessageBoxW(nullptr, wide.c_str(), L"StylizedIsland 启动失败", MB_OK | MB_ICONERROR);
        exitCode = 1;
    }

    si::LogInfo("=== StylizedIsland 退出，code=%d ===", exitCode);
    si::LogShutdown();
    return exitCode;
}
