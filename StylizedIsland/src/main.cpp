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

}  // namespace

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
        terrain.Generate(seed);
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
        terrain.Generate(seed);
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
        terrain.Generate(seed);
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

        si::LogInfo("--audit-falls A：动态行走（真实 PlayerController，%zu 段）", route.size() - 1);
        for (size_t i = 0; i + 1 < route.size(); ++i) {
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
                if (dist < 1.2f) break;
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
        si::LogInfo("--audit-falls A 完成：%d 次踩空（其中地形异常 %d），前跳 %d 次", fallEvents, terrainAnomalies,
                    teleports);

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
        terrain.Generate(seed);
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
