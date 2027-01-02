#include "render/Renderer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "core/Input.h"
#include "core/Log.h"
#include "ui/UiText.h"
#include "gameplay/GameSession.h"
#include "world/IniDoc.h"

using namespace DirectX;

namespace si {
namespace {
constexpr uint64_t kUploadBytesPerFrame = 2ull * 1024 * 1024;  // 每帧常量/顶点上传预算
constexpr uint32_t kTerrainSeed = 20261224u;

// 着色器目录：优先 exe 同级的 shaders/，否则退回工作目录下的 shaders/
std::wstring ResolveShaderRoot() {
    wchar_t exePath[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (len > 0) {
        const std::filesystem::path candidate = std::filesystem::path(exePath).parent_path() / L"shaders";
        if (std::filesystem::exists(candidate)) return candidate.wstring();
    }
    return L"shaders";
}

// 资源目录（assets/）：同样优先 exe 同级，其次工作目录
std::wstring ResolveAssetRoot() {
    wchar_t exePath[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (len > 0) {
        const std::filesystem::path candidate = std::filesystem::path(exePath).parent_path() / L"assets";
        if (std::filesystem::exists(candidate)) return candidate.wstring();
    }
    return L"assets";
}

float Saturate(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
// Halton 低差异序列（TAA 抖动相位）：base = 2 / 3，index 从 1 开始
float Halton(uint32_t index, uint32_t base) {
    float f = 1.0f;
    float r = 0.0f;
    while (index > 0u) {
        f /= static_cast<float>(base);
        r += f * static_cast<float>(index % base);
        index /= base;
    }
    return r;
}
float Smooth01(float t) {
    t = Saturate(t);
    return t * t * (3.0f - 2.0f * t);
}
// P2 V-14/V-15：运镜机位插值（eye / target 分别 lerp）
XMFLOAT3 Lerp3(const XMFLOAT3& a, const XMFLOAT3& b, float t) {
    t = Saturate(t);
    return XMFLOAT3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t);
}

// P2 V-13 / 环岛全环：GameFlow 阶段 + 当前门 → 顶部目标引导行文案（界面文案唯一来源仍是 UiText.h）
const char* ObjectiveTextForFlow(const GameFlow& flow) {
    switch (flow.Stage()) {
        case FlowStage::Intro: return UiText::ObjectiveIntro;
        case FlowStage::Gates:
            switch (flow.GateKind()) {
                case InteractKind::Light: return UiText::ObjectiveLantern;
                case InteractKind::Break: return UiText::ObjectiveRock;
                case InteractKind::Push: return UiText::ObjectiveBlock;
                default: return UiText::ObjectiveSummit;
            }
        case FlowStage::ToSummit: return UiText::ObjectiveAltar;   // 批次33：山顶神祠装置交互后才会结束游戏
        case FlowStage::Cleared: return UiText::ObjectiveClear;
        case FlowStage::Epilogue: return UiText::ObjectiveLeave;
        default: return nullptr;
    }
}

// 批次7（用户拍板 ③B）：光影改为**慢速昼夜循环**——时间独立于玩家进度（不再随门链/阶段变化）。
//   一个完整循环 12 分钟（720 s）：太阳仰角 0.28~1.20 rad 缓慢起伏（正午高白 → 黄昏低暖金 → 回升），
//   方位每循环转一周；起始相位 (elev 0.74, az 0.72) 与旧「默认上午」逐位一致 → 首帧画面不变。
//   高度同时决定色温 / 天空色板 / 雾色（RecomputeSun 里一套推导），所以只改这两个角就够。
constexpr float kDayCycleSeconds = 720.0f;
// 批次12：按用户提供的参考截图，恢复旧默认太阳（上午：仰角 0.74 rad ≈42°、方位 0.72）——
//   全新主线在西侧背光发暗，改为恢复原东南日照后与参考图一致（昼夜循环仍 720 s 慢速，独立于玩家进度）。
constexpr float kSunElevBase = 0.84f;    // 起始仰角（≈48°：阴影范围收敛、受光面更多 → 明暗对比清晰）
constexpr float kSunElevAmp = 0.46f;     // 仰角振幅：0.38（黄昏 ≈22° 暖金）~ 1.30（正午 ≈74°）
constexpr float kSunAzimBase = 0.72f;    // 起始方位（东南上午光，与参考截图一致）

// P4 V-28：石灯点光参数（克制——1 盏、低强度、暖色，只做环境染色）
constexpr float kLanternLightHeight = 2.30f;   // 灯室中心相对灯座落点的高度（save_lantern 灯室 y1.84..2.74，中心 2.29）
constexpr float kLanternLightRadius = 6.0f;    // 影响半径（米）：只染亮灯周围一小圈，远处无溢出
constexpr float kLanternLightIntensity = 1.0f;

// P1 V-08 收尾：碎石粒子参数可被岛 ini 的 [fx.debris] 覆盖（数量 / 初速 / 寿命 / 重力）。
// 该节不属于世界数据，IslandDesc 的未知键白名单不涉及；缺省值全部来自 DebrisPass::Params 常量。
void LoadDebrisParams(const std::wstring& iniPath, DebrisPass::Params& p) {
    IniDoc ini;
    if (!ini.Load(iniPath)) return;   // 岛 ini 已加载成功时不会走到这里；失败沿用代码常量

    uint32_t u = 0;
    float f = 0.0f;
    if (ini.GetUInt("fx.debris", "count", u)) {
        p.chunkCount = u < DebrisPass::kMaxChunks ? u : DebrisPass::kMaxChunks;
    }
    if (ini.GetUInt("fx.debris", "dust", u)) {
        p.dustCount = u < DebrisPass::kMaxDust ? u : DebrisPass::kMaxDust;
    }
    if (ini.GetFloat("fx.debris", "speed", f) && f > 0.0f) p.speed = f;
    if (ini.GetFloat("fx.debris", "life", f) && f > 0.0f) p.life = f;
    if (ini.GetFloat("fx.debris", "gravity", f) && f >= 0.0f) p.gravity = f;
    if (ini.GetFloat("fx.debris", "dust_life", f) && f > 0.0f) p.dustLife = f;
    if (ini.GetFloat("fx.debris", "dust_rise", f) && f >= 0.0f) p.dustRise = f;
}

// 批次2 / 环岛全环：神导光柱的位置色（HDR 显示色，写进 beacon_beam 顶点色 + extra.y 自发光吃 Bloom，
//   与 lantern_glow 同口径：过阈值才起辉）：
//   当前门按交互类型着色：Light 金（石灯）/ Break 青（击石）/ Push 紫（推块）/ ToSummit 红（登顶）/ 其余金
XMFLOAT4 BeaconColorForFlow(const GameFlow& flow) {
    if (flow.Stage() == FlowStage::Gates) {
        switch (flow.GateKind()) {
            case InteractKind::Light: return XMFLOAT4(1.80f, 1.48f, 0.76f, 0.0f);
            case InteractKind::Break: return XMFLOAT4(0.81f, 1.58f, 1.66f, 0.0f);
            case InteractKind::Push: return XMFLOAT4(1.30f, 0.86f, 1.71f, 0.0f);
            default: break;
        }
    }
    if (flow.Stage() == FlowStage::ToSummit) return XMFLOAT4(1.71f, 0.72f, 0.65f, 0.0f);
    return XMFLOAT4(1.80f, 1.53f, 0.90f, 0.0f);
}
}  // namespace

void Renderer::Init(HWND hwnd, uint32_t width, uint32_t height) {
    m_hwnd = hwnd;
    m_width = width;
    m_height = height;

    // V-27：性能回归 / 截帧（--bench / --bench-sweep / --shot）。默认全关，正常启动不受影响。
    // bench 固定机位 + 默认关 vsync（< 4 ms 的帧在 60 Hz vsync 下会被强制拉成 16.7 ms，测不出真值）
    m_bench = m_launch.bench;
    m_benchSweep = m_launch.benchSweep;
    if (m_bench) m_hudVisible = false;   // 回归测的是正常游戏画面（调试面板默认收起）
    if (m_bench) {
        m_vsync = (m_launch.benchVsync > 0);
        m_hudVisible = false;   // 调试面板关掉：回归测的是正常游戏画面（导航叠层仍渲染）
    }

    // 着色器编译器只依赖 dxcompiler.dll，与设备无关
    if (!m_compilerReady) {
        m_compiler.Create(ResolveShaderRoot());
        m_compilerReady = true;
    }

    // P1 V-07：加载岛数据（assets/islands/island_XX.ini），世界种子以其为准（首岛与硬编码 20261224 一致）
    const uint32_t islandId = static_cast<uint32_t>(m_launch.island > 0 ? m_launch.island : 1);
    const bool islandLoaded = m_world.LoadIsland(islandId);
    const uint32_t worldSeed = islandLoaded ? m_world.Desc().seed : kTerrainSeed;
    if (!islandLoaded) {
        LogWarn("P1/V-07 island_%02u.ini 加载失败，沿用硬编码首岛（seed %u）", islandId, kTerrainSeed);
    }

    // P1 V-08 收尾：击碎岩石的碎石粒子参数（代码常量缺省；岛 ini [fx.debris] 可覆盖）
    {
        DebrisPass::Params debrisParams{};
        if (islandLoaded) LoadDebrisParams(WorldRuntime::IslandPath(islandId), debrisParams);
        m_debrisPass.Configure(debrisParams);
        LogInfo("碎石粒子参数：碎石 %u 块 / 尘土 %u 团 / 初速 %.2f m/s / 寿命 %.2f s / 重力 %.1f m/s2",
                debrisParams.chunkCount, debrisParams.dustCount, debrisParams.speed, debrisParams.life,
                debrisParams.gravity);
    }

    // 地形 CPU 生成只做一次（设备丢失后直接复用）
    if (!m_terrainGenerated) {
        // 关卡地形雕刻（与 main.cpp BuildTerrainCarveInputs 同一口径）：
        //   主线台地+土路 / 物理阻门窄槽（Break+Push）/ 奖励支线 / 断崖地裂（断桥下挖）
        std::vector<XMFLOAT2> trail;
        std::vector<XMFLOAT2> keepNarrow;
        std::vector<std::vector<XMFLOAT2>> sideTrails;
        std::vector<Terrain::Gully> gullies;
        std::vector<Terrain::PavilionPad> pavilionPads;
        if (islandLoaded) {
            const IslandDesc& d = m_world.Desc();
            for (const IslandPoint& p : d.guide.path) trail.emplace_back(p.x, p.z);
            for (const InteractableDesc& it : d.interactables) {
                if (it.kind == InteractKind::Break || it.kind == InteractKind::Push) {
                    keepNarrow.emplace_back(it.x, it.z);
                }
            }
            for (const SideTrailDesc& st : d.sideTrails) {
                std::vector<XMFLOAT2> path;
                for (const IslandPoint& p : st.path) path.emplace_back(p.x, p.z);
                if (path.size() >= 2) sideTrails.push_back(std::move(path));
            }
            for (const GullyDesc& g : d.gullies) {
                Terrain::Gully out{};
                out.a = XMFLOAT2(g.a.x, g.a.z);
                out.b = XMFLOAT2(g.b.x, g.b.z);
                out.halfWidth = g.halfWidth;
                out.blend = g.blend;
                out.depth = g.depth;
                out.taperA = g.taperA;
                out.taperB = g.taperB;
                gullies.push_back(out);
            }
            for (const PavilionDesc& pv : d.pavilions) {
                Terrain::PavilionPad out{};
                out.center = XMFLOAT2(pv.pos.x, pv.pos.z);
                out.halfW = pv.halfW;
                out.halfD = pv.halfD;
                out.yaw = pv.yaw;
                out.stairLen = pv.stairLen;
                pavilionPads.push_back(out);
            }
        }
        m_terrain.Generate(worldSeed, trail, keepNarrow, sideTrails, gullies, pavilionPads);
        m_terrainGenerated = true;
    }
    // 植被网格 + 散布依赖地形数据，同样只生成一次
    if (!m_vegetationGenerated) {
        // 存档石灯周围保持通透（不长树/灌木/大石），保证拾光存档点亮眼可见
        std::vector<XMFLOAT2> clearings;
        if (islandLoaded) {
            for (const InteractableDesc& it : m_world.Desc().interactables) {
                if (it.kind == InteractKind::Light) clearings.emplace_back(it.x, it.z);
            }
            // 批次31：凉亭占地清植被（中心+四角+楼梯口多点清空树/灌木/岩石/草，避免穿模）
            for (const PavilionDesc& pv : m_world.Desc().pavilions) {
                const float fx = std::sin(pv.yaw), fz = std::cos(pv.yaw);
                const float rx = std::cos(pv.yaw), rz = -std::sin(pv.yaw);
                clearings.emplace_back(pv.pos.x, pv.pos.z);
                for (int sx = -1; sx <= 1; sx += 2) {
                    for (int sz = -1; sz <= 1; sz += 2) {
                        clearings.emplace_back(pv.pos.x + rx * pv.halfW * 0.85f * sx + fx * pv.halfD * 0.85f * sz,
                                               pv.pos.z + rz * pv.halfW * 0.85f * sx + fz * pv.halfD * 0.85f * sz);
                    }
                }
                clearings.emplace_back(pv.pos.x + fx * (pv.halfD + pv.stairLen * 0.5f),
                                       pv.pos.z + fz * (pv.halfD + pv.stairLen * 0.5f));
            }
        }
        m_vegetation.Generate(m_terrain, worldSeed, clearings);
        m_vegetationGenerated = true;
    }
    // 道具：读 assets/props.siprop（离线烘焙）并按地形/植被摆放，只做一次
    if (!m_propsGenerated) {
        if (m_props.Load(ResolveAssetRoot() + L"/props.siprop")) {
            // 批次19：恢复小船实例（excludeBoat=false）——该实例即玩家可见的小船（由驾船系统同步到码头位置），
            //   批次11 误传 true 把船整个隐藏掉了（用户反馈「我的船去哪里了」）
            m_props.Place(m_terrain, m_vegetation, worldSeed, false);
            // P1.5 H-04：主角换成正版 KayKit Knight 逐帧烘焙网格（缺文件时保留程序化 Q 版兜底）
            m_props.LoadHero(ResolveAssetRoot() + L"/hero.sihero");
        }
        m_propsGenerated = true;
    }
    // P1 V-07：建岛（尺寸校验 + 烘焙海图 + 初始化交互系统）→ 交互物实体挂到道具实例（须在 CreateGpu 之前）
    if (islandLoaded) {
        m_worldReady = m_world.BuildIslandCpu(&m_terrain);
        if (m_props.Loaded()) {
            m_props.SetupInteractables(m_world, m_terrain);
            // 批次2：跳跃平台（断桥桥面/跳台石台）+ 参道灯笼线实体化（同为静态实例，CreateGpu 之前）
            m_props.SetupJumpPads(m_world, m_terrain);
            m_props.SetupGuideLanterns(m_world, m_terrain);
            // 批次8：推块机关门（参道石门 + 推块机关凹槽）
            m_props.SetupBarriers(m_world, m_terrain);
            // 批次32：支线蓝色史莱姆 + 灵珠掉落物（动态实例，SyncSlimes 每帧同步）
            m_props.SetupSlimes(m_world, m_terrain);
            // 批次33：集齐四灵珠外观奖励——头顶灵珠光环（动态实例，UpdateHeroAura 每帧同步）
            m_props.SetupHeroAura();
        }
        LogInfo("P1/V-07 世界就绪：岛 %u「%s」seed=%u 交互物=%zu 海图=%s", m_world.Desc().id,
                m_world.Desc().name.c_str(), m_world.Desc().seed, m_world.Interactables().Count(),
                m_world.Map() ? "已烘焙" : "未烘焙");
    }

    m_camera.Reset();
    m_camera.SetFollowTerrain(&m_terrain);   // 原神式自由视角：向上看时相机贴地/入水抬升用
    RecomputeSun();


    // 路线 C：导航叠层状态归零（地图关闭、无图钉、罗盘隐藏；--demo-ui 时由假数据源逐帧填充）
    m_navState = NavState{};
    m_navEvents.clear();

    // 路线 C-06：音效占位（无声卡 / 后端不可用时静默降级，不影响初始化结果）
    m_audio.Init();

    // P0 V-05：M8+ 启动开关真正注入 GameSession（单岛先通：--island / --style / --demo-nav / --start=boat）
    // P1 V-07：世界运行时注入（交互系统 / 海图数据 / QuerySurface）
    m_gameSession.SetWorld(m_worldReady ? &m_world : nullptr);
    m_gameSession.SetDemoNav(m_launch.demoNav);
    m_gameSession.SetDemoUi(m_launch.demoUi);
    m_gameSession.SetActiveIsland(m_launch.island);
    m_gameSession.SetStyleIndex(m_launch.style);
    m_gameSession.SetStartOnBoat(m_launch.startOnBoat);
    m_gameSession.Init(m_terrain);

    // P0 V-03 / P0.5：默认相机 Follow（在角色/船身后跟拍）；Orbit 自由相机只由 Tab 漫游镜头进入
    m_camera.Reset();
    m_camera.SnapFollowBehind(m_gameSession.Player().Pose().yaw, m_gameSession.Mode() == GameMode::Sailing);
    // 第三人称转向：首帧就让 GameSession 拿到相机视线朝向（否则第一帧仍按 viewYaw=0 解释输入）
    {
        const XMFLOAT3 fwd = m_camera.Forward();
        m_gameSession.Nav().viewYaw = YawFromDir(fwd.x, fwd.z);
    }
    m_prevGameMode = m_gameSession.Mode();
    m_prevRoam = false;

    // V-27：bench / 截帧跳过开场运镜（否则固定机位会被 Intro 运镜覆盖），并切到指定观察机位
    if (m_bench) {
        m_gameSession.SkipIntro();
        static const char* kViewNames[] = {"hero", "torii", "far", "ocean", "sky"};
        const int view = std::clamp(m_launch.benchView, 0, 4);
        LogInfo("[V-27] bench 模式：view=%s frames=%d warmup=%d sweep=%d vsync=%d", kViewNames[view],
                m_launch.benchFrames, m_launch.benchWarmup, m_benchSweep ? 1 : 0, m_vsync ? 1 : 0);
        BenchSetConfig(m_benchSweep ? 0u : 15u);   // 单组合默认全开（O/B/N/T 都 1）
        BenchApplyView();
    }

    LogInfo("启动开关注入：demoNav=%d demoUi=%d island=%d style=%d startBoat=%d（默认相机 Follow；TAB 漫游镜头）",
            m_launch.demoNav ? 1 : 0, m_launch.demoUi ? 1 : 0, m_launch.island, m_launch.style,
            m_launch.startOnBoat ? 1 : 0);

    CreateDeviceSide();
    CreateSwapChainSide();

    LogInfo("渲染器初始化完成: %ux%u, %u 帧环形缓冲", m_width, m_height, kFrameCount);
}

void Renderer::CreateDeviceSide() {
    m_device.Create();
    // 着色器目标 profile 必须跟随设备能力（如 SM 6.5 的设备不能跑 6.6 DXIL）
    m_compiler.SetDeviceProfiles(m_device.VsProfile(), m_device.PsProfile());
    m_queue.Create(m_device.Get());
    m_uploader.Create(m_device, m_queue);
}

void Renderer::CreateSwapChainSide() {
    m_swapChain.Create(m_device, m_queue, m_hwnd, m_width, m_height, m_vsync);

    m_frames.Create(m_device.Get(), kFrameCount, kUploadBytesPerFrame);

    m_srvHeap.Create(m_device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 256, true, L"ShaderVisibleSRVHeap");
    m_srvHeap.Reset();

    m_profiler.Create(m_device.Get(), m_queue.Get(), kFrameCount, GpuProfiler::kMaxPasses);

    m_hud.Create(m_device.Get(), m_compiler, m_device.VsProfile(), m_device.PsProfile(), m_srvHeap, m_uploader,
                 m_swapChain.Format());

    // 路线 C：导航叠层（复用 HUD 的字体图集 SRV；自分配 2 张 SRV：海图底图 + 迷雾）
    m_navOverlay.CreateGpu(m_device.Get(), m_compiler, m_srvHeap, m_uploader, m_hud.FontSrvIndex(),
                           m_swapChain.Format());

    CreateSceneResources();

    m_frameCounter = 0;
    m_taaHistoryValid = false;
    m_prevJitterX = 0.0f;
    m_prevJitterY = 0.0f;
    m_taaPhase = 0;
    m_vramQuerySeconds = -1e9;   // 重建后立即刷新显存读数
}

void Renderer::CreateSceneResources() {
    // 四张连续 SRV：splat(t0) / ramp(t1) / 阴影数组(t2) / 主深度(t3)
    m_srvTableBase = m_srvHeap.Allocate(4);
    m_depthSrvIndex = m_srvTableBase + 3;
    m_terrain.CreateGpu(m_device.Get(), m_srvHeap, m_uploader, m_srvTableBase + 0);
    m_ramp.Create(m_device.Get(), m_uploader, m_srvHeap, m_srvTableBase + 1);
    m_shadowPass.Create(m_device.Get(), m_compiler, m_srvHeap, m_srvTableBase + 2);
    m_vegetation.CreateGpu(m_device.Get(), m_uploader);
    m_props.CreateGpu(m_device.Get(), m_uploader);

    m_skyPass.Create(m_device.Get(), m_compiler, kSceneColorFormat);
    m_terrainPass.Create(m_device.Get(), m_compiler, kSceneColorFormat);
    m_vegetationPass.Create(m_device.Get(), m_compiler, kSceneColorFormat);
    m_propPass.Create(m_device.Get(), m_compiler, kSceneColorFormat);
    m_debrisPass.Create(m_device.Get(), m_compiler, kSceneColorFormat);
    m_collectibles.Create(m_device.Get(), m_compiler, kSceneColorFormat, m_uploader);
    m_waterPass.Create(m_device.Get(), m_compiler, kSceneColorFormat);
    m_cloudPass.Create(m_device.Get(), m_compiler, kSceneColorFormat);

    // M5 后处理：HDR 场景目标 + SSAO + Bloom 金字塔 + ACES 合成（合成输出到后台缓冲格式）
    m_postPass.Create(m_device.Get(), m_compiler, m_srvHeap, m_width, m_height, m_swapChain.Format());

    CreateDepthTarget();
}

void Renderer::DestroySceneResources(bool waitForGpu) {
    if (waitForGpu && m_queue.Get()) m_queue.Flush();
    m_postPass.Destroy();
    m_cloudPass.Destroy();
    m_waterPass.Destroy();
    m_debrisPass.Destroy();
    m_collectibles.Destroy();
    m_propPass.Destroy();
    m_vegetationPass.Destroy();
    m_terrainPass.Destroy();
    m_skyPass.Destroy();
    m_shadowPass.Destroy();
    m_ramp.Destroy();
    m_props.DestroyGpu();
    m_vegetation.DestroyGpu();
    m_terrain.DestroyGpu();
    DestroyDepthTarget();
}

void Renderer::DestroySwapChainSide(bool waitForGpu) {
    if (waitForGpu && m_queue.Get()) m_queue.Flush();  // 保证 GPU 不再引用任何资源

    DestroySceneResources(false);
    m_navOverlay.Destroy();
    m_hud.Destroy();
    m_profiler.Destroy();
    m_frames.Destroy();
    m_srvHeap.Destroy();
    m_swapChain.Destroy();
}

void Renderer::CreateDepthTarget() {
    m_dsvHeap.Create(m_device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 2, false, L"MainDsvHeap");

    // R32_TYPELESS：DSV 用 D32_FLOAT，SRV 用 R32_FLOAT（水面 Pass 采样场景深度）
    D3D12_RESOURCE_DESC desc =
        Texture2DDesc(m_width, m_height, DXGI_FORMAT_R32_TYPELESS, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
    D3D12_CLEAR_VALUE clear{};
    clear.Format = DXGI_FORMAT_D32_FLOAT;
    clear.DepthStencil.Depth = 1.0f;
    clear.DepthStencil.Stencil = 0;

    const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
    SI_CHECK(m_device.Get()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                     D3D12_RESOURCE_STATE_DEPTH_WRITE, &clear,
                                                     IID_PPV_ARGS(&m_depth)),
             "CreateCommittedResource(MainDepth)");
    m_depth->SetName(L"MainDepthBuffer");

    D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
    dsv.Format = DXGI_FORMAT_D32_FLOAT;
    dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    dsv.Flags = D3D12_DSV_FLAG_NONE;
    dsv.Texture2D.MipSlice = 0;
    m_device.Get()->CreateDepthStencilView(m_depth.Get(), &dsv, m_dsvHeap.Cpu(0));

    // 同一资源的 SRV（写入 m_srvTableBase + 3）
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = DXGI_FORMAT_R32_FLOAT;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MostDetailedMip = 0;
    srv.Texture2D.MipLevels = 1;
    srv.Texture2D.PlaneSlice = 0;
    srv.Texture2D.ResourceMinLODClamp = 0.0f;
    m_device.Get()->CreateShaderResourceView(m_depth.Get(), &srv, m_srvHeap.Cpu(m_depthSrvIndex));
}

void Renderer::DestroyDepthTarget() {
    m_depth.Reset();
    m_dsvHeap.Destroy();
}

void Renderer::Shutdown() {
    m_audio.Shutdown();   // 路线 C-06：停掉占位音并释放音频后端（先于 GPU 销毁，无依赖顺序要求）
    if (m_queue.Get()) m_queue.Flush();
    DestroySwapChainSide(false);
    m_uploader.Destroy();
    m_queue.Destroy();
    m_device.Destroy();
    if (m_compilerReady) {
        m_compiler.Destroy();
        m_compilerReady = false;
    }
    LogInfo("渲染器已关闭");
}

void Renderer::Resize(uint32_t width, uint32_t height) {
    if (!m_swapChain.Valid() || width == 0 || height == 0) return;
    if (width == m_width && height == m_height && m_swapChain.Width() == width &&
        m_swapChain.Height() == height) {
        return;
    }

    m_width = width;
    m_height = height;

    m_queue.Flush();  // ResizeBuffers 前必须等 GPU 用完后台缓冲
    m_swapChain.Resize(width, height);
    DestroyDepthTarget();
    CreateDepthTarget();
    m_postPass.Resize(width, height);   // HDR 场景缓冲 / TAA 历史 / SSAO / Bloom 全部按新尺寸重建
    m_frameCounter = 0;
    m_taaHistoryValid = false;
    LogInfo("Renderer::Resize -> %ux%u", width, height);
}

// 设备丢失 / 演练共用的重建流程：丢弃全部 GPU 资源 → 重新创建设备、队列、交换链与场景资源。
// CPU 侧数据（地形/植被/道具网格与摆放、太阳色板）保留不动，CreateGpu 会从这些数据重新上传。
void Renderer::RebuildGpuResources(bool waitForGpu) {
    try {
        if (waitForGpu && m_queue.Get()) m_queue.Flush();  // 演练：先等 GPU 把 in-flight 命令跑完
        DestroySwapChainSide(false);  // 设备已丢失，不能再等 GPU
        m_uploader.Destroy();
        m_queue.Destroy();
        m_device.Destroy();

        m_device.Create();
        m_compiler.SetDeviceProfiles(m_device.VsProfile(), m_device.PsProfile());
        m_queue.Create(m_device.Get());
        m_uploader.Create(m_device, m_queue);
        CreateSwapChainSide();
    } catch (const std::exception& e) {
        LogError("设备重建失败: %s", e.what());
        throw;
    }
}

void Renderer::HandleDeviceLost() {
    LogWarn("检测到设备丢失，开始重建 GPU 资源...");
    RebuildGpuResources(false);
    LogInfo("设备重建完成，已恢复渲染");
}

void Renderer::DrillDeviceLost() {
    LogInfo("=== [演练] 模拟设备丢失：开始重建全部 GPU 资源 ===");
    RebuildGpuResources(true);
    LogInfo("=== [演练] GPU 重建完成，继续渲染 ===");
}

std::string Renderer::Narrow(const std::wstring& text) {
    std::string out;
    out.reserve(text.size());
    for (wchar_t c : text) out += (c < 0x80) ? static_cast<char>(c) : '?';
    return out;
}

// ─────────────────────────────────────────────────────────────
// 太阳 / 天空色板（显示色，直接写入 8bit 后台缓冲）
// ─────────────────────────────────────────────────────────────
void Renderer::RecomputeSun() {
    const float ce = std::cos(m_sunElevation);
    const float se = std::sin(m_sunElevation);
    m_sunDir = XMFLOAT3(ce * std::sin(m_sunAzimuth), se, ce * std::cos(m_sunAzimuth));

    // 高度决定色温：低角度暖金，高角度亮白（恢复旧参数，与参考截图一致）
    const float t = Smooth01((m_sunElevation - 0.10f) / 1.05f);

    m_sunColor = XMFLOAT4(1.0f, 0.70f + 0.26f * t, 0.42f + 0.44f * t, 0.30f + 0.20f * t);
    // 天空色板：按日照强度（day）在「暖金地平线」与「骨白偏蓝晴空」之间插值
    // （不再用地平线暖米色常量，否则默认低仰角天空带会发灰发青）
    const float day = Smooth01((m_sunElevation - 0.30f) / 0.45f);
    m_skyTop = XMFLOAT4(0.13f, 0.40f + 0.10f * day, 0.72f + 0.18f * day, 1.0f);
    m_skyHorizon = XMFLOAT4(0.99f - 0.34f * day, 0.84f - 0.02f * day, 0.68f + 0.30f * day, 1.0f);
    m_ambientTint = XMFLOAT4(0.40f, 0.47f, 0.72f, 0.75f - 0.22f * t);
}

// ─────────────────────────────────────────────────────────────
// 批次7：慢速昼夜循环（时间独立于玩家进度）
//   每帧按真实经过秒数推进 m_daySeconds（与门链/阶段/位置完全无关）；风车/水面等世界动画也不影响它。
//   首帧仍在 (elev 0.74, az 0.72) 默认上午，此后缓慢变化，重开（R）不重置天时。
// ─────────────────────────────────────────────────────────────
void Renderer::UpdateSunStage(float deltaSeconds) {
    if (deltaSeconds <= 0.0f) return;
    m_daySeconds += deltaSeconds;
    if (m_daySeconds >= kDayCycleSeconds) m_daySeconds = std::fmod(m_daySeconds, kDayCycleSeconds);
    const float phase = 6.2831853f * (m_daySeconds / kDayCycleSeconds);
    m_sunElevation = kSunElevBase + kSunElevAmp * std::sin(phase);
    m_sunAzimuth = kSunAzimBase + phase;
    RecomputeSun();
}

// ─────────────────────────────────────────────────────────────
// P2 V-14/V-15：流程演出机位（开场推镜 / 登顶环绕 / 面板关闭后的收束）
//   · 全部由 GameSession 的流程状态 + 当前 Follow 机位算出（纯函数，不改任何状态）
//   · 两种演出都用「eye + target」描述，再换算成相机轨道参数，与 Follow/漫游共用一套渲染数学
// ─────────────────────────────────────────────────────────────
Renderer::CineCamPose Renderer::ComputeCinePose() const {
    CineCamPose pose{};
    XMFLOAT3 followEye{};
    XMFLOAT3 followTarget{};
    m_camera.FollowPose(followEye, followTarget);

    // ── V-14 开场（批次2 出生构图）：先亮相「山顶鸟居 + 神导光柱」（前 30% 盯住山顶上空），
    //     再收束到角色背后 Follow 机位——一开场就把「沿着光柱往山顶走」的线性目标印进玩家视野 ──
    if (m_gameSession.IntroActive()) {
        const PlayerPose& pp = m_gameSession.Player().Pose();
        float sx = -2.0f, sz = -14.0f;
        if (m_worldReady) {
            sx = m_world.Desc().summit.x;
            sz = m_world.Desc().summit.z;
        }
        const float sh = m_terrain.HeightAt(sx, sz);
        const XMFLOAT3 summitLook(sx, sh + 14.0f, sz);   // 山顶上空（光柱中段，柱高 34 m）
        // 机位：出生点后上方、背对山顶方向——视线越过角色头顶直指山顶鸟居与光柱
        float dirX = pp.x - sx, dirZ = pp.z - sz;
        const float len = std::sqrt(dirX * dirX + dirZ * dirZ);
        if (len > 1e-3f) {
            dirX /= len;
            dirZ /= len;
        } else {
            dirX = 0.0f;
            dirZ = 1.0f;
        }
        const XMFLOAT3 startEye(pp.x + dirX * 7.0f, pp.y + 6.5f, pp.z + dirZ * 7.0f);
        const float t = m_gameSession.IntroProgress();
        const float lookT = Smooth01(Saturate((t - 0.30f) / 0.70f));   // 前 30% 盯山顶，之后视线收到角色
        const float eyeT = Smooth01(Saturate((t - 0.45f) / 0.55f));    // 机位稍慢半拍收束（视线先到）
        pose.eye = Lerp3(startEye, followEye, eyeT);
        pose.target = Lerp3(summitLook, followTarget, lookT);
        return pose;
    }

    // ── P2 V-17 落水/越界/掉出世界的短表现：保持 Follow 机位 + 衰减轻晃（角色下沉由 hero 实例做） ──
    if (m_gameSession.RespawnActive()) {
        const float p = m_gameSession.RespawnProgress();
        const float damp = (1.0f - p) * (1.0f - p);
        pose.eye = followEye;
        pose.target = followTarget;
        pose.eye.x += std::sin(p * 57.0f) * 0.10f * damp;
        pose.eye.y += std::sin(p * 43.0f + 1.3f) * 0.07f * damp;
        pose.target.x += std::sin(p * 49.0f + 2.4f) * 0.05f * damp;
        pose.target.z += std::sin(p * 37.0f + 0.6f) * 0.05f * damp;
        return pose;
    }

    // ── V-15 登顶结算：环绕运镜（≈120°/3.6 s）→ 面板关闭后 0.55 s 收束回 Follow ──
    const PlayerPose& pp = m_gameSession.Player().Pose();
    const float cine = m_gameSession.CineSeconds();
    const float orbitT = Saturate(cine / GameSession::kResultOrbitSeconds);

    // 环绕基准 = 进入结算时的 Follow 机位（从当前视角接上，不跳镜）
    const float dx = followEye.x - followTarget.x;
    const float dy = followEye.y - followTarget.y;
    const float dz = followEye.z - followTarget.z;
    const float d0 = std::sqrt(dx * dx + dy * dy + dz * dz);
    const float yaw0 = (d0 > 1e-3f) ? std::atan2(dx, dz) : 0.0f;
    const float pitch0 = (d0 > 1e-3f) ? std::asin(std::clamp(dy / d0, -1.0f, 1.0f)) : 0.27f;
    const float dist0 = (d0 > 1e-3f) ? d0 : 6.0f;

    auto orbitAt = [&](float t) {
        CineCamPose p{};
        const float e = Smooth01(t);
        p.target = Lerp3(followTarget, XMFLOAT3(pp.x, pp.y + 1.35f, pp.z), e);
        const float yaw = yaw0 + 2.1f * e;                    // 环绕扫过 ≈120°
        const float pitch = pitch0 + (0.34f - pitch0) * e;
        const float dist = dist0 + (8.6f - dist0) * e;
        const float cp = std::cos(pitch);
        const float sp = std::sin(pitch);
        p.eye = XMFLOAT3(p.target.x + dist * cp * std::sin(yaw), p.target.y + dist * sp,
                         p.target.z + dist * cp * std::cos(yaw));
        return p;
    };

    pose = orbitAt(orbitT);
    if (m_gameSession.Cine() == GameSession::CineKind::ResultReturn) {
        const float r = Saturate(m_gameSession.CineReturnSeconds() / GameSession::kResultReturnSeconds);
        const CineCamPose end = orbitAt(1.0f);
        pose.eye = Lerp3(end.eye, followEye, Smooth01(r));
        pose.target = Lerp3(end.target, followTarget, Smooth01(r));
    }
    return pose;
}

void Renderer::ApplyCinePose(const CineCamPose& pose) {
    const float dx = pose.eye.x - pose.target.x;
    const float dy = pose.eye.y - pose.target.y;
    const float dz = pose.eye.z - pose.target.z;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (dist < 1e-3f) return;
    const float yaw = std::atan2(dx, dz);
    const float pitch = std::asin(std::clamp(dy / dist, -1.0f, 1.0f));
    m_camera.SetCinematicOrbit(pose.target, yaw, pitch, dist);
}

// ─────────────────────────────────────────────────────────────
// V-27 性能回归 / 截帧
// ─────────────────────────────────────────────────────────────
namespace {
// 中位数（拷贝排序，样本只有几百个，开销可忽略）
float MedianOf(std::vector<float> v) {
    if (v.empty()) return 0.0f;
    const size_t mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + mid, v.end());
    return v[mid];
}
}  // namespace

void Renderer::BenchSetConfig(uint32_t config) {
    m_benchConfig = config & 15u;
    m_outlineVisible = (m_benchConfig & 1u) != 0;
    m_bloomEnabled = (m_benchConfig & 2u) != 0;
    m_ssaoEnabled = (m_benchConfig & 4u) != 0;
    m_taaEnabled = (m_benchConfig & 8u) != 0;
    m_taaHistoryValid = false;
    m_taaPhase = 0;
    m_benchFrameNo = 0;
    m_benchCollected = 0;
    m_benchTotals.clear();
    m_benchWall.clear();
    for (std::vector<float>& s : m_benchPass) s.clear();
    m_benchLastTick = 0.0;
}

void Renderer::BenchApplyView() {
    const PlayerPose& pp = m_gameSession.Player().Pose();
    // V-27 默认（view=0）：俯视角色脚下——脚底与地面接触阴影、角色自阴影最容易暴露浮空/acne
    XMFLOAT3 target(pp.x, pp.y + 0.35f, pp.z);
    // 太阳方位 ≈0.72 rad，影子朝 -X-Z 方向投；机位放在 +X+Z 一侧朝里看，影子才会朝镜头铺开
    float yaw = pp.yaw;
    float pitch = 0.62f;
    float dist = 3.4f;
    switch (std::clamp(m_launch.benchView, 0, 4)) {
        case 1: {   // 鸟居（山顶）：俯视柱脚与地面接触处，最容易看出浮空 / 接触阴影断开
            float gx = -2.0f, gz = -14.0f;
            if (m_worldReady) {
                gx = m_world.Desc().summit.x;
                gz = m_world.Desc().summit.z;
            }
            target = XMFLOAT3(gx, m_terrain.HeightAt(gx, gz) + 1.0f, gz);
            yaw = 0.9f + 3.14159265f;
            pitch = 0.42f;
            dist = 9.0f;
            break;
        }
        case 2: {   // 远景全景：整岛 + 三级级联同时入画
            XMFLOAT3 c(0.0f, 18.0f, 0.0f);
            if (m_worldReady) c = XMFLOAT3(m_world.Desc().center.x, 18.0f, m_world.Desc().center.z);
            target = c;
            yaw = 0.72f + 3.14159265f;
            pitch = 0.58f;
            dist = 150.0f;
            break;
        }
        case 3: {   // 码头边海面：水面 + 船影 + 岸边道具
            float gx = -22.0f, gz = 146.0f;
            if (m_worldReady) {
                gx = m_world.Desc().dock.x;
                gz = m_world.Desc().dock.z;
            }
            target = XMFLOAT3(gx, 0.8f, gz);
            yaw = 0.4f;
            pitch = 0.26f;
            dist = 13.0f;
            break;
        }
        case 4: {   // 以天空为主：低对比度画面，用来验证 TAA 的读带宽/内容依赖
            target = XMFLOAT3(pp.x, pp.y + 18.0f, pp.z);
            yaw = pp.yaw;
            pitch = -0.55f;   // 机位在目标下方 → 镜头抬头
            dist = 6.0f;
            break;
        }
        default: break;
    }
    m_camera.SetCinematicOrbit(target, yaw, pitch, dist);
}

void Renderer::BenchTick(uint32_t frameIndex) {
    if (!m_bench || m_benchDone) return;
    constexpr uint32_t kSlots = 16;

    // 墙钟帧间隔：含等待该帧资源 + 提交 + 呈现（与看门狗/计时器口径一致，反映真实帧节奏）
    const double now = std::chrono::duration<double, std::milli>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    const double wall = (m_benchLastTick > 0.0) ? (now - m_benchLastTick) : 0.0;
    m_benchLastTick = now;

    // 预热 + 3 帧读回延迟（Profiler 的 Collect 在本帧开头读回 3 帧前的数据）
    const uint32_t firstSample = static_cast<uint32_t>(std::max(m_launch.benchWarmup, 0)) + 3u;
    const uint32_t frameBudget = static_cast<uint32_t>(std::max(m_launch.benchFrames, 1));
    if (m_benchFrameNo >= firstSample && m_benchCollected < frameBudget) {
        const uint32_t passCount = std::min(m_profiler.PassCount(frameIndex), kSlots);
        if (m_benchCollected == 0) {
            // 首个采样帧确定 Pass 布局（各级固定 14 个槽）
            for (uint32_t i = 0; i < passCount; ++i) m_benchPass[i].reserve(frameBudget);
            m_benchTotals.reserve(frameBudget);
            m_benchWall.reserve(frameBudget);
        }
        for (uint32_t i = 0; i < passCount; ++i) {
            m_benchPass[i].push_back(m_profiler.PassMs(frameIndex, i));
        }
        m_benchTotals.push_back(m_profiler.TotalMs(frameIndex));
        if (wall > 0.0 && wall < 1000.0) m_benchWall.push_back(static_cast<float>(wall));
        ++m_benchCollected;
    }
    ++m_benchFrameNo;

    if (m_benchCollected >= frameBudget) {
        // 记录当前组合的结果
        char line[512];
        char cfg[8];
        std::snprintf(cfg, sizeof(cfg), "%02u", m_benchConfig);
        int written = std::snprintf(line, sizeof(line), "[BENCH] cfg=%s O=%u B=%u N=%u T=%u  total=%.3f  wall=%.3f  |",
                                    cfg, (m_benchConfig & 1u) ? 1u : 0u, (m_benchConfig & 2u) ? 1u : 0u,
                                    (m_benchConfig & 4u) ? 1u : 0u, (m_benchConfig & 8u) ? 1u : 0u,
                                    MedianOf(m_benchTotals), MedianOf(m_benchWall));
        for (uint32_t i = 0; i < kSlots && written > 0 && written < (int)sizeof(line); ++i) {
            if (m_benchPass[i].empty()) continue;
            const char* name = m_benchPass[i].size() ? m_profiler.PassName(frameIndex, i) : "";
            if (name == nullptr || name[0] == '\0') continue;
            written += std::snprintf(line + written, sizeof(line) - static_cast<size_t>(written), " %s=%.3f",
                                     name, MedianOf(m_benchPass[i]));
        }
        m_benchReport += line;
        m_benchReport += "\n";
        LogInfo("%s", line);

        if (m_benchSweep && m_benchConfig < 15u) {
            BenchSetConfig(m_benchConfig + 1u);
        } else {
            BenchFinish();
        }
    }
}

void Renderer::BenchFinish() {
    m_benchDone = true;
    char head[256];
    std::snprintf(head, sizeof(head), "# V-27 bench：view=%d frames=%d warmup=%d vsync=%d sweep=%d (单位 ms，中位数)\n",
                  std::clamp(m_launch.benchView, 0, 4), m_launch.benchFrames, m_launch.benchWarmup,
                  m_vsync ? 1 : 0, m_benchSweep ? 1 : 0);
    m_benchReport = std::string(head) + m_benchReport;
    std::ofstream out("bench_report.txt", std::ios::binary | std::ios::trunc);
    if (out) {
        out.write(m_benchReport.data(), static_cast<std::streamsize>(m_benchReport.size()));
        out.close();
        LogInfo("[V-27] bench 完成，结果写入 bench_report.txt");
    } else {
        LogWarn("[V-27] bench 结果写入 bench_report.txt 失败（工作目录不可写？）");
    }
}


// ─────────────────────────────────────────────────────────────
// 每帧
// ─────────────────────────────────────────────────────────────
void Renderer::Frame(const FrameContext& ctx) {
    if (!m_swapChain.Valid() || m_width == 0 || m_height == 0 || !ctx.input) return;

    const uint32_t frameIndex = m_frameCounter % kFrameCount;
    FrameSlot& slot = m_frames[frameIndex];

    // 1) 等待该帧资源被 GPU 释放
    if (slot.fenceValue != 0) m_queue.WaitForFenceValue(slot.fenceValue);

    // 2) 读回上一轮已完成的 GPU 计时（此时数据一定就绪）
    m_profiler.Collect(frameIndex);
    if (m_bench) BenchTick(frameIndex);

    // 3) 重置命令行与上传竞技场
    SI_CHECK(slot.allocator->Reset(), "CommandAllocator::Reset");
    slot.upload.Reset();
    SI_CHECK(slot.list->Reset(slot.allocator.Get(), nullptr), "CommandList::Reset");
    ID3D12GraphicsCommandList* list = slot.list.Get();

    m_profiler.BeginFrame(list, frameIndex);

    // 4) 输入 → 玩法 → 相机（场景固定：太阳/天空在 Init 里算一次，运行时不提供环境调参）
    // P0 V-01/V-02：真实模式 GameSession 是玩法与 mapOpen 的唯一状态机；
    //               --demo-ui 只是数据源开关（假位姿 / 假事件 / 叠层管 M），叠层本身始终渲染
    m_gameSession.Update(ctx.deltaSeconds, *ctx.input, m_terrain);
    // P4 V-29：太阳时段随流程推进（开场上午 → 登顶黄金时刻）；重开回 Intro 时自动缓回清晨
    UpdateSunStage(ctx.deltaSeconds);
    // P2 V-19：关卡重开边沿——收集物可视条目整体重建（清掉「已拾取缩没」的残留），
    //   交互物实例由下面的 SyncInteractables 按复位后的状态自动回位（石灯灭 / 岩石重现 / 石块回起点）
    if (m_gameSession.ConsumeLevelRestart()) {
        m_collectibles.Reset();
        LogInfo("[V-19] 渲染侧复位：收集物可视条目重建");
    }
    const float aspect = static_cast<float>(m_width) / static_cast<float>(m_height);

    // 4.1) 路线 C：真实模式直接以 GameSession::Nav() 为叠层状态（C 的 UI 状态写回同一份，跨帧保持）；
    //      --demo-ui 下仍用假数据源填充 Renderer 内的 m_navState
    NavState& nav = m_demoUi ? m_navState : m_gameSession.Nav();
    nav.screenW = m_width;
    nav.screenH = m_height;
    // P0.5：--demo-ui 的假海图打开时不允许进入漫游（与真实模式「海图打开时 Tab 忽略」一致）
    if (m_demoUi && nav.mapOpen && m_gameSession.RoamMode()) {
        m_gameSession.SetRoam(false);
    }
    const bool roam = m_gameSession.RoamMode();
    // P2 V-14/V-15：流程演出中（开场 3 s 运镜 / 登顶环绕与结算面板）——玩法已由 GameSession 冻结，
    // 相机改由本次 Frame 末尾的 ComputeCinePose 直接驱动（不吃鼠标/键盘，也不做输入驱动的相机更新）
    const bool cineBusy = m_gameSession.CineBusy();
    // P1 V-10：真实模式世界事件（交互触发 / 发现 / 存档…）→ m_navEvents → 横幅队列 + 占位音效
    if (!m_demoUi) {
        m_gameSession.DrainWorldEvents(m_navEvents);
    }
    // P1 V-08：交互物状态变化同步到道具实例（石灯点亮发光 / 岩石击碎消失 / 石块推走）
    if (m_worldReady) {
        m_props.SyncInteractables(m_world, m_terrain, m_uploader);
        // 批次8：推块机关门——解锁推块入槽后，参道石门沉入地下让出前方道路（R 重置时升回）
        m_props.SyncBarriers(m_world, ctx.deltaSeconds, m_terrain, m_uploader);
        // 批次32：支线蓝色史莱姆（跳跃/受击鼓胀/死亡缩没）+ 灵珠（漂浮/自转/拾取隐藏）
        m_props.SyncSlimes(m_gameSession.Slimes(), m_terrain, m_uploader);
        // P1 V-08 收尾：岩石击碎 → 原位置播碎石 + 尘土（岩石实例的隐藏逻辑不变；粒子播完自清）
        for (const Props::BreakBurst& b : m_props.PendingBreaks()) {
            m_debrisPass.SpawnBurst(b.x, b.y, b.z);
            LogInfo("[FX] 岩石击碎 @(%.1f, %.1f, %.1f)：碎石 %u 块 + 尘土 %u 团", b.x, b.y, b.z,
                    m_debrisPass.GetParams().chunkCount, m_debrisPass.GetParams().dustCount);
        }
        m_props.ClearPendingBreaks();
        // 批次2：神导光柱——跟随流程目标点贴地 + 阶段变色（金/青/紫/红），自发光吃现有 Bloom；
        //   未加载流程 / Epilogue（乘船离岛）时隐藏。位置与颜色不变时 CPU/GPU 均零开销。
        {
            float ox = 0.0f, oz = 0.0f;
            m_gameSession.Flow().Objective(ox, oz);
            const bool hide = !m_gameSession.Flow().Inited() ||
                              m_gameSession.Flow().Stage() == FlowStage::Epilogue;
            m_props.UpdateBeacon(ox, oz, BeaconColorForFlow(m_gameSession.Flow()), hide, m_uploader, m_terrain);
        }
        // P1 V-16：收集物外观——悬浮 / 缓慢自转 / 拾取缩没；拾取那一帧复用碎石池放一小簇金色闪屑
        m_collectibles.Update(ctx.deltaSeconds, static_cast<float>(ctx.totalSeconds), m_world, m_terrain);
        for (const CollectiblePass::Burst& b : m_collectibles.PendingBursts()) {
            m_debrisPass.SpawnPickupBurst(b.x, b.y, b.z);
            LogInfo("[FX] 收集物拾取 @(%.1f, %.1f, %.1f)：金色闪屑 12 颗", b.x, b.y, b.z);
        }
        m_collectibles.ClearPendingBursts();
    }
    m_debrisPass.Update(ctx.deltaSeconds, m_terrain);
    // --demo-ui 演示层不参与漫游：漫游中冻结假时钟/假事件，且 M/Esc 不再由图内消费（Esc 交给 HandleBack 先退漫游）
    if (m_demoUi && !roam) {
        m_navOverlay.AdvanceDemo(nav, m_navEvents, ctx.deltaSeconds, static_cast<float>(ctx.totalSeconds));
    }
    // 真实模式 handleMapKeys=false：M/Esc 只由 GameSession/HandleBack 管，叠层只做图内交互（缩放/平移/图钉）
    m_navOverlay.UpdateInput(*ctx.input, nav, ctx.deltaSeconds, m_demoUi && !roam);

    // 4.1b) 路线 C-06 音效占位：本帧世界事件 → 占位音效；地图开合 / 上下船状态跳变 → UI 音
    //        （事件由 A / 假数据源写入 m_navEvents；Audio 自己记住上一次 mapOpen/onBoat，同值不重复触发）
    for (const WorldEvent& e : m_navEvents) m_audio.PlayEvent(e);
    m_audio.OnMapOpenChanged(nav.mapOpen);
    m_audio.OnOnBoatChanged(nav.onBoat);

    // 4.2) 路线 A：先注入 boating/heading/target，再切 Follow——
    // 这样 SetMode(Follow) 能用最新的 headingYaw 直接对准船尾背后，不停错角度。
    // A-07：Transition 模式下在角色/船目标点间按进度插值（最短弧插值 yaw），相机平滑过桥不跳变。
    // P0.5：漫游镜头期间跳过 Follow 注入（玩法已冻结，相机由 Orbit 自由驱动）
    if (!roam && m_gameSession.Mode() == GameMode::Transition) {
        const PlayerPose& pp = m_gameSession.Player().Pose();
        const BoatPose& bp = m_gameSession.Boat().Pose();
        const float t = m_gameSession.TransitionT();
        const bool toSailing = (m_gameSession.TransitionTarget() == GameMode::Sailing);
        // 进度 0 = 过渡起点侧目标点，1 = 终点侧目标点
        const XMFLOAT3 fromPt = toSailing ? XMFLOAT3(pp.x, pp.y + 1.6f, pp.z) : XMFLOAT3(bp.x, 1.0f, bp.z);
        const XMFLOAT3 toPt = toSailing ? XMFLOAT3(bp.x, 1.0f, bp.z) : XMFLOAT3(pp.x, pp.y + 1.6f, pp.z);
        const float fromYaw = toSailing ? pp.yaw : bp.yaw;
        const float toYaw = toSailing ? bp.yaw : pp.yaw;
        float dyaw = toYaw - fromYaw;
        while (dyaw > 3.14159265f) dyaw -= 6.28318530f;
        while (dyaw < -3.14159265f) dyaw += 6.28318530f;
        m_camera.SetFollowTarget(XMFLOAT3(fromPt.x + (toPt.x - fromPt.x) * t,
                                          fromPt.y + (toPt.y - fromPt.y) * t,
                                          fromPt.z + (toPt.z - fromPt.z) * t));
        m_camera.SetFollowBoating(toSailing);   // 相机拉远/拉近随过渡进度平滑收敛
        m_camera.SetFollowHeading(fromYaw + dyaw * t);
    } else if (!roam && m_gameSession.Mode() == GameMode::Sailing) {
        const BoatPose& bp = m_gameSession.Boat().Pose();
        m_camera.SetFollowTarget(XMFLOAT3(bp.x, 1.0f, bp.z));
        m_camera.SetFollowBoating(true);
        m_camera.SetFollowHeading(bp.yaw);
    } else if (!roam) {
        const PlayerPose& pp = m_gameSession.Player().Pose();
        m_camera.SetFollowTarget(XMFLOAT3(pp.x, pp.y + 1.6f, pp.z));
        m_camera.SetFollowBoating(false);
        m_camera.SetFollowHeading(pp.yaw);
    }

    // A-07：传送边沿（下船/R 重置场景）→ 作废 TAA 历史；仅 R（场景重置）才把视角重置为上方俯瞰
    if (m_gameSession.ConsumeTeleported()) {
        m_taaHistoryValid = false;
    }
    if (m_gameSession.ConsumeSceneReset()) {
        // P0 V-03：默认 Follow 下 R 回存档点后相机直接复位到角色背后（不再掉进 Orbit 全景）；
        // 过渡期若手动用 C 切到了 Orbit，仍按旧行为回俯瞰视角
        if (m_camera.GetMode() == Camera::Mode::Follow) {
            m_camera.SnapFollowBehind(m_gameSession.Player().Pose().yaw, false);
        } else {
            m_camera.Reset();   // Orbit 全景俯视（岛心正上方高俯视）
        }
    }

    // P0.5：漫游镜头进出边沿 —— 进入时 Orbit 从当前 Follow 机位无缝接管（支点/偏航/俯仰/视距沿用，不跳镜）；
    //       退出时回到进入前的 Follow 状态（玩家冻结期间位姿未变 → 原位恢复）。R 在漫游中由 Camera 复位机位，
    //       游玩态才由 GameSession 回存档点（见 GameInput 分流）
    if (roam && !m_prevRoam) {
        XMFLOAT3 followTarget;
        if (m_gameSession.Mode() == GameMode::Sailing) {
            const BoatPose& bp = m_gameSession.Boat().Pose();
            followTarget = XMFLOAT3(bp.x, 1.0f, bp.z);
        } else {
            const PlayerPose& pp = m_gameSession.Player().Pose();
            followTarget = XMFLOAT3(pp.x, pp.y + 1.6f, pp.z);
        }
        m_camera.EnterRoamFromFollow(followTarget, m_camera.Yaw(), m_camera.Pitch(), m_camera.Distance());
        LogInfo("[P0.5] 相机进入漫游 Orbit：target=(%.1f, %.1f, %.1f) yaw=%.2f pitch=%.2f dist=%.1f",
                followTarget.x, followTarget.y, followTarget.z, m_camera.Yaw(), m_camera.Pitch(),
                m_camera.Distance());
    } else if (!roam && m_prevRoam) {
        m_camera.ExitRoamToFollow();
        LogInfo("[P0.5] 相机退出漫游 → Follow（原位恢复）");
    }
    m_prevRoam = roam;

    // A-05 收尾：mode 切换（上/下船）时自动切到 Follow 相机（P0 V-06：static 局部改成员）
    // P0.5：漫游中不切（模式冻结不变）；C 切相机已移除，相机只在游玩 Follow / 漫游 Orbit 两态
    if (m_gameSession.Mode() != m_prevGameMode) {
        if (!roam && !cineBusy) m_camera.SetMode(Camera::Mode::Follow);
        m_prevGameMode = m_gameSession.Mode();
    }

    // P2 V-14/V-15：演出机位——开场从海面/码头一侧推进到角色落位，登顶环绕 + 面板关闭后收束回 Follow。
    // 演出结束的那一帧把相机拨回 Follow（运镜终点就是 Follow 机位，收束时不跳镜）。
    if (cineBusy) {
        ApplyCinePose(ComputeCinePose());
    } else if (m_prevCine) {
        m_camera.EndCinematic();
    }
    m_prevCine = cineBusy;

    // 4.3) 相机更新：开图时冻结相机输入（滚轮 / 左键归海图用，避免同时拖动相机）；关图恢复
    // V-27：bench 模式用固定机位（每帧重设，避免被 Follow / 演出机位覆盖）→ 逐 Pass 计时可比
    if (m_bench) {
        BenchApplyView();
    } else if (!nav.mapOpen && !cineBusy) {
        m_camera.Update(*ctx.input, ctx.deltaSeconds, aspect);
    }
    // P1 过渡（V-10 最小填充）：真实模式罗盘对齐——viewYaw 取相机视线方向的地面投影
    // （契约约定 forward = (sin viewYaw, 0, cos viewYaw)；Camera::Yaw() 是轨道角，须用 Forward 换算）
    if (!m_demoUi) {
        const XMFLOAT3 fwd = m_camera.Forward();
        nav.viewYaw = YawFromDir(fwd.x, fwd.z);
    }

    // 4.5) M5b TAA：Halton(2,3) 亚像素抖动（NDC，±0.5 px）加到投影矩阵上；关闭时抖动为 0 且重置历史。
    // 相位只在相机运动（未抖动 viewProj 与上一帧不同）时推进：相机静止时冻结在当前相位，
    // 否则 16 相位循环会让静止画面在 ±0.5 px 内持续微晃（看起来就是“镜头在抖”）。
    constexpr uint32_t kTaaPhases = 16;
    const bool taaReset = !m_taaEnabled || !m_taaHistoryValid;
    const XMMATRIX viewProjNoJitter = m_camera.ViewProjNoJitter();
    XMFLOAT4X4 curNoJitter{};
    XMStoreFloat4x4(&curNoJitter, viewProjNoJitter);
    const bool cameraMoved = (std::memcmp(&curNoJitter, &m_prevViewProj, sizeof(curNoJitter)) != 0);
    if (m_taaEnabled && cameraMoved) m_taaPhase = (m_taaPhase + 1u) % kTaaPhases;
    float jitterX = 0.0f;
    float jitterY = 0.0f;
    if (m_taaEnabled) {
        jitterX = (Halton(m_taaPhase + 1u, 2u) - 0.5f) * 2.0f / static_cast<float>(m_width);
        jitterY = (Halton(m_taaPhase + 1u, 3u) - 0.5f) * 2.0f / static_cast<float>(m_height);
    }
    m_camera.SetJitter(jitterX, jitterY);

    // 5) 组装每帧常量
    PerFrameConstants pfc{};
    const XMFLOAT3 camPos = m_camera.Position();
    {
        const XMMATRIX viewProj = m_camera.ViewProj();
        const XMMATRIX invViewProj = XMMatrixInverse(nullptr, viewProj);
        XMStoreFloat4x4(&pfc.viewProj, viewProj);
        XMStoreFloat4x4(&pfc.invViewProj, invViewProj);

        // TAA 历史重投影用上一帧未抖动 viewProj + 上一帧抖动偏移；写入后记录本帧状态供下一帧用
        pfc.prevViewProj = m_prevViewProj;
        pfc.taaParams = XMFLOAT4(0.90f, taaReset ? 0.0f : 1.0f, jitterX, jitterY);
        pfc.taaParams2 = XMFLOAT4(m_prevJitterX, m_prevJitterY, m_taaEnabled ? 1.0f : 0.0f, 0.0f);
        XMStoreFloat4x4(&m_prevViewProj, viewProjNoJitter);
        m_prevJitterX = jitterX;
        m_prevJitterY = jitterY;
        m_taaHistoryValid = m_taaEnabled;

        pfc.cameraPosition = XMFLOAT4(camPos.x, camPos.y, camPos.z, static_cast<float>(ctx.totalSeconds));
        pfc.sunDirection = XMFLOAT4(m_sunDir.x, m_sunDir.y, m_sunDir.z, 1.0f);
        pfc.sunColor = m_sunColor;
        pfc.skyTop = m_skyTop;
        pfc.skyHorizon = m_skyHorizon;
        pfc.ambientTint = m_ambientTint;

        // P4 V-28：石灯点光——只有「石灯已点亮」时给 1 盏低强度暖光（未点亮 = 强度 0，着色器整段跳过）。
        // 灯位取交互系统里那颗 Light 的落点，高度抬到灯室中心（与 lantern_glow 发光罩同心）。
        pfc.pointLightPosRadius = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
        pfc.pointLightColorIntensity = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
        if (m_worldReady && m_gameSession.LanternLit()) {
            const InteractableSystem& sys = m_world.Interactables();
            for (size_t i = 0; i < sys.Count(); ++i) {
                const uint16_t idx = static_cast<uint16_t>(i);
                if (sys.Desc(idx).kind != InteractKind::Light) continue;
                const float lx = sys.Desc(idx).x;
                const float lz = sys.Desc(idx).z;
                const float ly = m_terrain.HeightAt(lx, lz) + kLanternLightHeight;
                pfc.pointLightPosRadius = XMFLOAT4(lx, ly, lz, kLanternLightRadius);
                pfc.pointLightColorIntensity = XMFLOAT4(1.0f, 0.66f, 0.32f, kLanternLightIntensity);
                break;
            }
        }
        // V-20：z = Poisson 核半径统一缩放（1.0 = 用 StylizedLighting.hlsl 里的近/远核常量），
        //       w = 1 / 阴影图边长（纹素尺寸，替掉着色器里写死的 2048）
        // 批次12：恢复旧阴影强度 0.92（与参考截图一致）
        pfc.shadowParams = XMFLOAT4(static_cast<float>(ShadowPass::kCascadeCount), 0.92f, 1.0f,
                                    1.0f / static_cast<float>(ShadowPass::kSize));
        pfc.fogParams = XMFLOAT4(260.0f, 1200.0f, 0.9f, 0.0f);
        pfc.windParams = XMFLOAT4(0.6f, 0.7f, static_cast<float>(ctx.totalSeconds), 1.0f);
        pfc.screenParams =
            XMFLOAT4(static_cast<float>(m_width), static_cast<float>(m_height),
                     1.0f / static_cast<float>(m_width), 1.0f / static_cast<float>(m_height));

        // 风之杖式动态水：小帆船周围的泡沫环（半径取船体半长，随缩放）
        // A-05 收尾：任何模式都用 BoatPose 驱动 boat 实例位姿（P1：码头改为西南缓滩后，
        // 步行态下船也必须停在 BoatPose 的 dock 处，不能留在 Props::Place 自动摆的旧位置），再读回 waterFx。
        // 风之杖标准：模型 yaw = headingYaw（已卷绕），去掉拍脑袋负号；世界矩阵由 PropPass
        // 用 Scale * RotationY(yaw) * Translation(pos) 组合，与本地 forward 轴一致。
        if (m_props.BoatCount() > 0) {
            const BoatPose& bp = m_gameSession.Boat().Pose();
            // 渲染 yaw = headingYaw + BOAT_MODEL_YAW_OFFSET（模型本地船头为 +X，-90° 校正）
            m_props.UpdateBoatInstance(bp.x, 0.0f, bp.z,
                                       bp.yaw + BoatController::BOAT_MODEL_YAW_OFFSET,
                                       0.0f, m_uploader);
        }
        pfc.waterFx = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
        const int boatMesh = m_props.FindMesh("boat");
        if (boatMesh >= 0 && !m_props.Instances(static_cast<uint32_t>(boatMesh)).empty()) {
            const PropInstance& boat = m_props.Instances(static_cast<uint32_t>(boatMesh)).front();
            pfc.waterFx = XMFLOAT4(boat.position.x, boat.position.z, 2.55f * boat.scale, 1.0f);
        }

        // A-07：hero 动态实例——PlayerPose 驱动 Q 版小人（步行/下船过渡显示，驾船/上船过渡隐藏 scale=0）
        {
            const PlayerPose& hp = m_gameSession.Player().Pose();
            const bool heroVisible = (m_gameSession.Mode() == GameMode::OnFoot) ||
                                     (m_gameSession.Mode() == GameMode::Transition &&
                                      m_gameSession.TransitionTarget() == GameMode::OnFoot);
            // P1.5 H-04：正版骑士已按 1.60 m 实高烘焙，缩放直接用 1.0（原 Q 版占位是 1.2）
            const float heroScale = m_props.HeroAnimLoaded() ? 1.0f : 1.2f;
            // P2 V-17：落水/越界短表现期间角色加速下沉；其余时刻偏移为 0
            m_props.UpdateHeroInstance(hp.x, hp.y + m_gameSession.RespawnSink(), hp.z, hp.yaw,
                                       heroVisible ? heroScale : 0.0f, m_uploader);

            // 批次33：集齐四颗灵珠解锁的新外观奖励——灵珠神装（金白配色）+ 头顶旋转灵珠光环
            const bool outfitUnlocked = m_gameSession.Slimes().AppearanceUnlocked();
            m_props.SetHeroRewardAppearance(outfitUnlocked, m_uploader);
            m_props.UpdateHeroAura(hp.x, hp.y + m_gameSession.RespawnSink(), hp.z,
                                   hp.yaw + static_cast<float>(ctx.totalSeconds) * 1.6f,
                                   (heroVisible && outfitUnlocked) ? heroScale : 0.0f, m_uploader);

            // P4 V-31：脚下柔边接触暗斑——跟随 PlayerPose；隐藏/落水下沉时强度归零（不在地面留斑）
            const bool heroContactOn = heroVisible && m_gameSession.RespawnSink() <= 0.0f;
            m_props.UpdateHeroContact(m_terrain, hp.x, hp.z, 0.58f, heroContactOn ? 0.55f : 0.0f, m_uploader);

            // P1.5 H-05/H-06：本帧姿态同时喂帧常量（主通道/描边 + 本帧常量缓冲）与道具 pass（阴影 b1）
            const HeroAnimPose heroPose = m_gameSession.Hero().Pose();
            pfc.heroAnim0 = heroPose.anim0;
            pfc.heroAnim1 = heroPose.anim1;
            m_props.SetHeroAnim(heroPose.anim0, heroPose.anim1);
        }

        // A-06 船尾航迹：BoatController 24 点环形缓冲 → b1 WakeConstantsCB（Water.hlsl 画渐隐弧形尾迹）
        {
            WakeConstantsCB wake{};
            const BoatController& bc = m_gameSession.Boat();
            const int wakeN = bc.WakeCount();
            wake.count = static_cast<uint32_t>(wakeN);
            wake.nowTime = bc.WakeTime();
            wake.lifetime = kWakeLifetime;
            wake.sampleInterval = kWakeSampleInterval;
            for (int i = 0; i < wakeN && i < static_cast<int>(kWakeMaxPoints); ++i) {
                const BoatController::WakeSample& s = bc.WakeSamples()[i];
                wake.points[i] = {s.x, s.z, s.birth, 0.0f};
            }
            m_waterPass.UpdateWake(wake);
        }

        // M5 后处理参数：Bloom 强度 / 曝光 / SSAO 强度 / SSAO 半径倍率（关闭时把强度置 0，链路照常跑以便 A/B 对比）
        // P4 V-31：SSAO 强度 0.80 → 0.86（接触缝略压深，配合收窄的半径不产生大范围脏灰）
        pfc.postParams = XMFLOAT4(m_bloomEnabled ? 0.38f : 0.0f, 0.92f, m_ssaoEnabled ? 0.86f : 0.0f, 1.0f);

        m_shadowPass.Update(invViewProj, camPos, m_camera.NearZ(), m_camera.FarZ(), m_camera.Distance(), m_sunDir,
                            pfc);
    }

    const D3D12_GPU_VIRTUAL_ADDRESS cbAddr = slot.upload.Write(&pfc, sizeof(pfc), 256);

    const uint32_t backBufferIndex = m_swapChain.CurrentBackBufferIndex();
    ID3D12Resource* backBuffer = m_swapChain.BackBuffer(backBufferIndex);
    const D3D12_CPU_DESCRIPTOR_HANDLE backRtv = m_swapChain.Rtv(backBufferIndex);
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = m_postPass.SceneRtv();   // 场景全部画到 HDR 中间目标
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_dsvHeap.Cpu(0);

    {
        D3D12_RESOURCE_BARRIER barrier =
            MakeTransition(backBuffer, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
        list->ResourceBarrier(1, &barrier);
    }

    // ── Pass 0：CSM 阴影（地形 + 植被 + 道具） ──
    m_profiler.BeginPass(list, frameIndex, 0, "SHADOW");
    m_shadowPass.Render(list, m_terrain, m_vegetation, &m_vegetationPass, m_props, &m_propPass);
    m_profiler.EndPass(list, frameIndex, 0);

    // ── Pass 1：天空 ──
    m_profiler.BeginPass(list, frameIndex, 1, "SKY");
    m_skyPass.Render(list, cbAddr, rtv, m_width, m_height);
    m_profiler.EndPass(list, frameIndex, 1);

    // ── Pass 2：地形（含水下焦散） ──
    m_profiler.BeginPass(list, frameIndex, 2, "TERRAIN");
    m_terrainPass.Render(list, cbAddr, rtv, dsv, m_terrain, m_srvHeap, m_srvTableBase, m_width, m_height);
    m_profiler.EndPass(list, frameIndex, 2);

    // ── Pass 3：道具（地标/建筑/小帆船 + 接触阴影 + 细描边，共用主深度） ──
    m_profiler.BeginPass(list, frameIndex, 3, "PROP");
    m_propPass.Render(list, cbAddr, rtv, dsv, m_props, m_srvHeap, m_srvTableBase, m_width, m_height, m_outlineVisible);
    // P1 V-16：收集物小物件（与道具同源 Ramp 着色 + 描边，写主深度 → 也吃全屏墨线）
    m_collectibles.Render(list, cbAddr, rtv, dsv, slot.upload, m_srvHeap, m_srvTableBase, m_width, m_height,
                          m_outlineVisible);
    m_profiler.EndPass(list, frameIndex, 3);

    // ── Pass 4：碎石粒子（击碎岩石的碎块 + 尘土；无粒子时不提交任何 Draw，缓冲每帧从上传竞技场重建） ──
    m_profiler.BeginPass(list, frameIndex, 4, "DEBRIS");
    {
        D3D12_VERTEX_BUFFER_VIEW chunkVb{};
        D3D12_VERTEX_BUFFER_VIEW dustVb{};
        uint32_t chunkVerts = 0;
        uint32_t dustVerts = 0;
        m_debrisPass.BuildVertices(camPos, slot.upload, chunkVb, chunkVerts, dustVb, dustVerts);
        m_debrisPass.Render(list, cbAddr, rtv, dsv, chunkVb, chunkVerts, dustVb, dustVerts, m_srvHeap,
                            m_srvTableBase, m_width, m_height);
    }
    m_profiler.EndPass(list, frameIndex, 4);

    // 主深度：DEPTH_WRITE → PIXEL_SHADER_RESOURCE（全屏描边读深度）。
    // 此时深度缓冲里只有地形 + 道具，不含植被/草：否则 1~2 px 粗的草叶会被当成深度不连续处整株描成墨色
    {
        D3D12_RESOURCE_BARRIER depthToSrv = MakeTransition(
            m_depth.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &depthToSrv);
    }

    // ── Pass 5：全屏深度/法线描边（Roberts Cross → 墨线 alpha 混合盖到 HDR 场景；随后由 TAA 抗锯齿）。
    //            植被 / 水面 / 云在它之后绘制，会自然覆盖落在它们背后的墨线，所以草簇与树冠不会被描成黑边 ──
    m_profiler.BeginPass(list, frameIndex, 5, "OUTLINE");
    m_postPass.RenderOutline(list, cbAddr, m_srvHeap, m_depthSrvIndex, m_outlineVisible ? 0.85f : 0.0f);
    m_profiler.EndPass(list, frameIndex, 5);

    // 主深度：PIXEL_SHADER_RESOURCE → DEPTH_WRITE（植被写主深度）
    {
        D3D12_RESOURCE_BARRIER depthToWrite = MakeTransition(
            m_depth.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        list->ResourceBarrier(1, &depthToWrite);
    }

    // ── Pass 6：植被（树/灌木/草簇/岩石，实例化 + 风场，与地形/道具共用主深度） ──
    m_profiler.BeginPass(list, frameIndex, 6, "VEG");
    m_vegetationPass.Render(list, cbAddr, rtv, dsv, m_vegetation, m_srvHeap, m_srvTableBase, m_width, m_height);
    m_profiler.EndPass(list, frameIndex, 6);

    // 主深度：DEPTH_WRITE → PIXEL_SHADER_RESOURCE（水面 Pass 要采样它做遮挡与水深）
    {
        D3D12_RESOURCE_BARRIER depthToSrv = MakeTransition(
            m_depth.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &depthToSrv);
    }

    // ── Pass 7：分层海水（全屏解析海面，alpha 混合到场景与后台缓冲） ──
    m_profiler.BeginPass(list, frameIndex, 7, "WATER");
    m_waterPass.Render(list, cbAddr, rtv, m_width, m_height, m_srvHeap, m_srvTableBase);
    m_profiler.EndPass(list, frameIndex, 7);

    // 主深度：PIXEL_SHADER_RESOURCE → DEPTH_WRITE（云团要深度测试，下一帧地形也要清深度）
    {
        D3D12_RESOURCE_BARRIER depthToWrite = MakeTransition(
            m_depth.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        list->ResourceBarrier(1, &depthToWrite);
    }

    // ── Pass 8：云团 billboard（每帧 42 顶点上传，深度测试、不写深度） ──
    m_profiler.BeginPass(list, frameIndex, 8, "CLOUD");
    {
        const D3D12_VERTEX_BUFFER_VIEW cloudVb =
            m_cloudPass.BuildBillboards(camPos, static_cast<float>(ctx.totalSeconds), slot.upload);
        m_cloudPass.Render(list, cbAddr, rtv, dsv, cloudVb, m_width, m_height);
    }
    m_profiler.EndPass(list, frameIndex, 8);

    // 主深度：DEPTH_WRITE → PIXEL_SHADER_RESOURCE（TAA / SSAO 采样深度重建世界点/法线）
    {
        D3D12_RESOURCE_BARRIER depthToSrv = MakeTransition(
            m_depth.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &depthToSrv);
    }

    // ── Pass 9：TAA（Halton 抖动投影 + 历史重投影 + 3×3 邻域 AABB clamp） ──
    m_profiler.BeginPass(list, frameIndex, 9, "TAA");
    m_postPass.RenderTaa(list, cbAddr, m_srvHeap, m_depthSrvIndex, taaReset);
    m_profiler.EndPass(list, frameIndex, 9);

    // ── Pass 10：SSAO（半分辨率 AO + 深度双边模糊） ──
    m_profiler.BeginPass(list, frameIndex, 10, "SSAO");
    m_postPass.RenderSsao(list, cbAddr, m_srvHeap, m_depthSrvIndex);
    m_profiler.EndPass(list, frameIndex, 10);

    // ── Pass 11：Bloom 金字塔（亮部预过滤 → 1/4、1/8、1/16 降采样 → 逐级上采样累加） ──
    m_profiler.BeginPass(list, frameIndex, 11, "BLOOM");
    m_postPass.RenderBloom(list, cbAddr, m_srvHeap);
    m_profiler.EndPass(list, frameIndex, 11);

    // ── Pass 12：合成（TAA 结果 × SSAO + Bloom → ACES）→ 后台缓冲 ──
    m_profiler.BeginPass(list, frameIndex, 12, "POST");
    m_postPass.RenderComposite(list, cbAddr, m_srvHeap, backRtv, m_width, m_height);
    m_postPass.RestoreTargets(list);   // 自持 RT 切回 RENDER_TARGET，供下一帧写入
    m_profiler.EndPass(list, frameIndex, 12);

    // 主深度：PIXEL_SHADER_RESOURCE → DEPTH_WRITE（下一帧地形要清深度）
    {
        D3D12_RESOURCE_BARRIER depthToWrite = MakeTransition(
            m_depth.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        list->ResourceBarrier(1, &depthToWrite);
    }

    // ── Pass 13：HUD（直接画在已色调映射的后台缓冲上，不经 HDR/TAA/Bloom） ──
    m_profiler.BeginPass(list, frameIndex, 13, "HUD");
    {
        ComposeHudData(ctx.cpuMs, ctx.fps, ctx.totalSeconds);
        m_hud.Build(m_hudData);
        if (m_hud.HasContent()) {
            m_hud.Render(list, slot.upload, m_srvHeap, m_width, m_height);
        }
        // P0 V-02：导航叠层画在调试面板之后，始终渲染（--demo-ui 只是数据源开关）；
        // 与调试面板解耦——面板默认收起，叠层贴顶居中；面板展开时用顶部留白把罗盘/横幅让到面板下方
        {
            float topInset = 0.0f;
            if (m_hudVisible) {
                // 面板高度随行数变化，这里按 Hud::Build 的同一公式算
                const float lineH = (BitmapFont::kGlyphH + 3.0f) * m_hudData.scale;
                const float panelBottom =
                    14.0f + (static_cast<float>(m_hudData.lines.size()) + 1.6f) * lineH + 20.0f;
                topInset = panelBottom + 8.0f;
            }
            m_navOverlay.SetTopInsetPx(topInset);
            // P2 V-13：顶部目标引导行文案随 GameFlow 阶段切换（--demo-ui 假数据源不参与流程）
            const char* objectiveText = m_demoUi ? nullptr : ObjectiveTextForFlow(m_gameSession.Flow());
            // P2 V-14/V-15：流程演出叠层（开场字幕 + 淡入黑场 / 登顶金色横幅 + 结算面板）
            FlowUi flowUi{};
            flowUi.introActive = m_gameSession.IntroActive();
            flowUi.introProgress = m_gameSession.IntroProgress();
            flowUi.introFade = 1.0f - Smooth01(flowUi.introProgress / 0.30f);   // 前 0.9 s 由黑场淡入
            flowUi.resultActive = m_gameSession.ResultPanelVisible();
            if (flowUi.resultActive) {
                flowUi.resultAlpha =
                    Saturate((m_gameSession.CineSeconds() - GameSession::kResultPanelDelay) / 0.35f);
                flowUi.elapsedSeconds = m_gameSession.Flow().Elapsed();   // V-15：用时取 GameFlow::Elapsed()
                flowUi.collected = m_gameSession.CollectedCount();        // 收集 x / 8 取世界运行时当前计数
                flowUi.collectedTotal = m_gameSession.CollectibleTotal();
                flowUi.slimePearls = m_gameSession.Slimes().RewardCount();        // 批次33：支线灵珠 x / 4
                flowUi.slimePearlTotal = static_cast<uint32_t>(m_gameSession.Slimes().Total());
                flowUi.lanternLit = m_gameSession.LanternLit();
            }
            m_navOverlay.Build(nav, m_navEvents.data(), static_cast<uint32_t>(m_navEvents.size()), roam,
                               objectiveText, &flowUi);
            m_navOverlay.Render(list, slot.upload, m_srvHeap, m_width, m_height);
        }
        m_navEvents.clear();   // 本帧事件只消费一次（横幅队列在 NavOverlay 内）
    }
    m_profiler.EndPass(list, frameIndex, 13);

    // ── 提交 ──

    D3D12_RESOURCE_BARRIER toPresent =
        MakeTransition(backBuffer, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    list->ResourceBarrier(1, &toPresent);

    m_profiler.Resolve(list, frameIndex);

    SI_CHECK(slot.list->Close(), "CommandList::Close");
    m_queue.Execute(list);

    m_device.CheckDeviceRemoved();
    m_swapChain.Present(m_vsync, !m_vsync);
    m_device.CheckDeviceRemoved();

    slot.fenceValue = m_queue.Signal();
    ++m_frameCounter;
}

void Renderer::ComposeHudData(double cpuMs, double fps, double totalSeconds) {
    // 面板文案全部来自 UiText.h（中文 UTF-8；汉字用 BitmapFont 中文点阵，ASCII 仍走 5×7）
    m_hudData.title = UiText::HudTitle;
    m_hudData.showPanel = m_hudVisible;
    m_hudData.gradientBackground = false;
    m_hudData.screenW = m_width;
    m_hudData.screenH = m_height;
    m_hudData.scale = 2.0f;
    m_hudData.lines.clear();

    char buf[256];
    const uint32_t frameIndex = m_frameCounter % kFrameCount;

    m_hudData.lines.push_back({std::string(UiText::HudAdapter) + Narrow(m_device.AdapterName()), 0xFFBFF0FFu});

    std::snprintf(buf, sizeof(buf), UiText::HudRes, m_width, m_height, m_vsync ? UiText::On : UiText::Off,
                  totalSeconds);
    m_hudData.lines.push_back({buf, 0xFFBFF0FFu});

    std::snprintf(buf, sizeof(buf), UiText::HudFps, fps, cpuMs);
    m_hudData.lines.push_back({buf, 0xFFFFF2C4u});

    // M7：显存读数每 0.5 s 刷新一次（DXGI QueryVideoMemoryInfo 是进程本地显存用量，不是单资源精确值）
    if (totalSeconds - m_vramQuerySeconds > 0.5) {
        m_vramMB = m_device.LocalVideoMemoryUsedMB();
        m_vramQuerySeconds = totalSeconds;
    }
    if (m_vramMB >= 0) {
        std::snprintf(buf, sizeof(buf), UiText::HudGpu, m_profiler.TotalMs(frameIndex), m_vramMB);
    } else {
        std::snprintf(buf, sizeof(buf), UiText::HudGpuOnly, m_profiler.TotalMs(frameIndex));
    }
    m_hudData.lines.push_back({buf, 0xFFFFF2C4u});

    const uint32_t passCount = m_profiler.PassCount(frameIndex);
    for (uint32_t i = 0; i < passCount; ++i) {
        std::snprintf(buf, sizeof(buf), UiText::HudPass, UiText::PassLabel(m_profiler.PassName(frameIndex, i)),
                      m_profiler.PassMs(frameIndex, i));
        m_hudData.lines.push_back({buf, 0xFF9AE6B4u});
    }

    const uint32_t terrainTris = m_terrain.TriangleCount();
    const uint32_t vegTris = m_vegetation.TriangleCount();
    const uint32_t propTris = m_props.TriangleCount();
    const uint32_t propExtraTris = m_props.OutlineTriangleCount() + m_props.ContactTriangleCount();
    const uint32_t cloudTris = 7u * 2u;
    // 后处理全屏三角形各 1：描边 1（开启时）+ TAA 1 + SSAO 2 + Bloom 7（预过滤 1 + 降采样 3 + 上采样 3）+ 合成 1
    const uint32_t postDc = 11u + (m_outlineVisible ? 1u : 0u);
    const uint32_t postTris = postDc;
    const uint32_t hudTris = m_hud.VertexCount() / 3 + m_navOverlay.LastFrameTriangles();
    // DrawCall：阴影(地形 3 + 植被投影 3×Ns + 道具 3×M) + 天空 1 + 地形 1 + 植被 N + 道具(接触 1 + 主体 M + 描边 K)
    //           + 水面 1 + 云团 1 + 后处理 postDc（描边 + TAA + SSAO 2 + Bloom 7 + 合成）+ HUD 1
    //           + 路线 C 导航叠层（P0 起恒开：罗盘/面板/海图/迷雾/前景 1~4 次，按当前可见层计）
    uint32_t vegKinds = 0;
    uint32_t vegShadowKinds = 0;
    for (uint32_t k = 0; k < Vegetation::kKindCount; ++k) {
        const VegKind kind = static_cast<VegKind>(k);
        if (m_vegetation.InstanceCount(kind) > 0) {
            ++vegKinds;
            if (kind != VegKind::Grass) ++vegShadowKinds;
        }
    }
    const uint32_t propMeshes = m_props.ActiveMeshCount();
    const uint32_t propOutline = m_outlineVisible ? m_props.OutlineMeshCount() : 0;
    // P1 V-08 收尾：碎石粒子只在击碎瞬间有内容（无粒子时该 Pass 不提交 Draw）
    const uint32_t debrisChunks = m_debrisPass.AliveChunks();
    const uint32_t debrisDust = m_debrisPass.AliveDust();
    const uint32_t debrisDc = (debrisChunks > 0 ? 1u : 0u) + (debrisDust > 0 ? 1u : 0u);
    const uint32_t debrisTris = debrisChunks * 8u + debrisDust * 2u;
    // P1 V-16：收集物小物件（拾取缩没完成后不再提交 Draw）
    const uint32_t collectibleTris = m_collectibles.TriangleCount();
    const uint32_t collectibleDc = m_collectibles.DrawCallCount(m_outlineVisible);
    const uint32_t hudDc = m_hudVisible ? 1u : 0u;   // 调试面板收起（--demo-ui 默认）时 HUD 不提交绘制
    const uint32_t dcCount = 3u + 3u * vegShadowKinds + 3u * propMeshes + 1u + 1u + vegKinds +
                             (m_props.ContactIndexCount() > 0 ? 1u : 0u) + propMeshes + propOutline + debrisDc +
                             collectibleDc + 1u + 1u + postDc + hudDc + m_navOverlay.LastFrameDrawCalls();
    std::snprintf(buf, sizeof(buf), UiText::HudTris,
                  terrainTris + vegTris + propTris + propExtraTris + debrisTris + collectibleTris + cloudTris +
                      postTris + hudTris,
                  terrainTris, vegTris, propTris, dcCount);
    m_hudData.lines.push_back({buf, 0xFFBFF0FFu});

    std::snprintf(buf, sizeof(buf), UiText::HudPost, m_taaEnabled ? UiText::On : UiText::Off,
                  m_ssaoEnabled ? UiText::On : UiText::Off, m_bloomEnabled ? UiText::On : UiText::Off);
    m_hudData.lines.push_back({buf, 0xFFFFF2C4u});

    // P5 V-34：音频后端读数（xaudio2 / winmm / silent）——实机确认 V-33 的音效到底走没走通
    std::snprintf(buf, sizeof(buf), UiText::HudAudio, m_audio.BackendName());
    m_hudData.lines.push_back({buf, 0xFFFFF2C4u});

    std::snprintf(buf, sizeof(buf), UiText::HudVeg, m_vegetation.InstanceCount(VegKind::Tree),
                  m_vegetation.InstanceCount(VegKind::Bush), m_vegetation.InstanceCount(VegKind::Rock),
                  m_vegetation.InstanceCount(VegKind::Grass));
    m_hudData.lines.push_back({buf, 0xFF9AE6B4u});

    std::snprintf(buf, sizeof(buf), UiText::HudProp, m_props.InstanceTotal(), propMeshes, m_props.BoatCount(),
                  m_outlineVisible ? UiText::On : UiText::Off);
    m_hudData.lines.push_back({buf, 0xFF9AE6B4u});

    // P1.5 H-08：主角动画读数（基础循环段 + 一次性动作混入权重；驾船时显示隐藏态）
    {
        char animBuf[128] = {};
        std::snprintf(buf, sizeof(buf), UiText::HudHero,
                      m_gameSession.Hero().DebugLine(animBuf, static_cast<int>(sizeof(animBuf))));
        m_hudData.lines.push_back({buf, 0xFF9AE6B4u});
    }

    // 批次32：战斗读数（灵珠奖励计数 / 剩余蓝色史莱姆）
    {
        const SlimeSystem& sl = m_gameSession.Slimes();
        std::snprintf(buf, sizeof(buf), UiText::HudBattle, sl.RewardCount(), static_cast<unsigned>(sl.Total()),
                      static_cast<unsigned>(sl.AliveCount()), sl.MoveSpeedMultiplier());
        m_hudData.lines.push_back({buf, 0xFF9AE6B4u});
    }

    // CAM YAW 卷绕到 [0, 360)，避免航行相机跟随 headingYaw 时一直累加（451°→91°）
    const bool roaming = m_gameSession.RoamMode();
    if (roaming) {
        // P0.5：漫游镜头读数 —— 相机世界位置 + 偏航/俯仰/距离（取景/查阴影用）
        const XMFLOAT3 cp = m_camera.Position();
        float roamYawDeg = m_camera.Yaw() * 57.29578f;
        while (roamYawDeg < 0.0f) roamYawDeg += 360.0f;
        while (roamYawDeg >= 360.0f) roamYawDeg -= 360.0f;
        std::snprintf(buf, sizeof(buf), UiText::HudCamRoam, cp.x, cp.y, cp.z, roamYawDeg,
                      m_camera.Pitch() * 57.29578f, m_camera.Distance());
        m_hudData.lines.push_back({buf, 0xFFFFC24Du});
    } else {
        float camYawDeg = m_camera.Yaw() * 57.29578f;
        while (camYawDeg < 0.0f) camYawDeg += 360.0f;
        while (camYawDeg >= 360.0f) camYawDeg -= 360.0f;
        std::snprintf(buf, sizeof(buf), UiText::HudCam, m_camera.Distance(), camYawDeg,
                      m_camera.Pitch() * 57.29578f);
        m_hudData.lines.push_back({buf, 0xFFBFF0FFu});
    }

    if (m_demoUi && !roaming) {
        m_hudData.lines.push_back({UiText::HudDemoNav, 0xFFFFC24Du});
    }
    if (roaming) {
        // P0.5：漫游态面板行（徽标 + 漫游操作行）；游玩态按键行见下
        m_hudData.lines.push_back({UiText::RoamBadge, 0xFFFFC24Du});
        m_hudData.lines.push_back({UiText::RoamKeys, 0xFF8FA8C0u});
    } else {
        m_hudData.lines.push_back({UiText::HudKeyCam, 0xFF8FA8C0u});
        m_hudData.lines.push_back({UiText::HudKeyMisc, 0xFF8FA8C0u});
    }
}

// 路线 C（P0 V-01）+ P0.5：Esc 分层返回（海图 → 漫游 → 退出）
//   真实模式读 GameSession 的 mapOpen / roam（关图 SetMapOpen(false) / 退漫游 SetRoam(false)，同源 WantsFreeCursor）
//   --demo-ui 读叠层的 nav.mapOpen，再退回 GameSession 漫游
bool Renderer::HandleBack() {
    if (m_demoUi) {
        if (m_navState.mapOpen) {
            m_navState.mapOpen = false;
            return true;
        }
    } else if (m_gameSession.MapOpen()) {
        m_gameSession.SetMapOpen(false);
        return true;
    }
    if (m_gameSession.RoamMode()) {
        m_gameSession.SetRoam(false);
        return true;
    }
    return false;
}

}  // namespace si
