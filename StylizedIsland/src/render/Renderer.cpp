#include "render/Renderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "core/Input.h"
#include "core/Log.h"
#include "ui/UiText.h"
#include "gameplay/GameSession.h"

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
}  // namespace

void Renderer::Init(HWND hwnd, uint32_t width, uint32_t height) {
    m_hwnd = hwnd;
    m_width = width;
    m_height = height;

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

    // 地形 CPU 生成只做一次（设备丢失后直接复用）
    if (!m_terrainGenerated) {
        m_terrain.Generate(worldSeed);
        m_terrainGenerated = true;
    }
    // 植被网格 + 散布依赖地形数据，同样只生成一次
    if (!m_vegetationGenerated) {
        m_vegetation.Generate(m_terrain, worldSeed);
        m_vegetationGenerated = true;
    }
    // 道具：读 assets/props.siprop（离线烘焙）并按地形/植被摆放，只做一次
    if (!m_propsGenerated) {
        if (m_props.Load(ResolveAssetRoot() + L"/props.siprop")) {
            m_props.Place(m_terrain, m_vegetation, worldSeed);
        }
        m_propsGenerated = true;
    }
    // P1 V-07：建岛（尺寸校验 + 烘焙海图 + 初始化交互系统）→ 交互物实体挂到道具实例（须在 CreateGpu 之前）
    if (islandLoaded) {
        m_worldReady = m_world.BuildIslandCpu(&m_terrain);
        if (m_props.Loaded()) m_props.SetupInteractables(m_world, m_terrain);
        LogInfo("P1/V-07 世界就绪：岛 %u「%s」seed=%u 交互物=%zu 海图=%s", m_world.Desc().id,
                m_world.Desc().name.c_str(), m_world.Desc().seed, m_world.Interactables().Count(),
                m_world.Map() ? "已烘焙" : "未烘焙");
    }

    m_camera.Reset();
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

    // 高度决定色温：低角度暖金，高角度亮白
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
    // P1 V-10：真实模式世界事件（交互触发 / 发现 / 存档…）→ m_navEvents → 横幅队列 + 占位音效
    if (!m_demoUi) {
        m_gameSession.DrainWorldEvents(m_navEvents);
    }
    // P1 V-08：交互物状态变化同步到道具实例（石灯点亮发光 / 岩石击碎消失 / 石块推走）
    if (m_worldReady) {
        m_props.SyncInteractables(m_world, m_terrain, m_uploader);
    }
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
        // 第三人称转向修复：移动中不自动回正（防 camera-relative 绕圈），停步后再回正到角色背后
        const GameActions& act = m_gameSession.Actions();
        m_camera.SetFollowMoving(act.moveX != 0.0f || act.moveZ != 0.0f);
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
        if (!roam) m_camera.SetMode(Camera::Mode::Follow);
        m_prevGameMode = m_gameSession.Mode();
    }

    // 4.3) 相机更新：开图时冻结相机输入（滚轮 / 左键归海图用，避免同时拖动相机）；关图恢复
    if (!nav.mapOpen) {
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
        pfc.shadowParams = XMFLOAT4(static_cast<float>(ShadowPass::kCascadeCount), 0.92f, 1.35f, 0.0f);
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
            m_props.UpdateHeroInstance(hp.x, hp.y, hp.z, hp.yaw, heroVisible ? 1.2f : 0.0f, m_uploader);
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
        pfc.postParams = XMFLOAT4(m_bloomEnabled ? 0.38f : 0.0f, 0.92f, m_ssaoEnabled ? 0.80f : 0.0f, 1.0f);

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
    m_profiler.EndPass(list, frameIndex, 3);

    // 主深度：DEPTH_WRITE → PIXEL_SHADER_RESOURCE（全屏描边读深度）。
    // 此时深度缓冲里只有地形 + 道具，不含植被/草：否则 1~2 px 粗的草叶会被当成深度不连续处整株描成墨色
    {
        D3D12_RESOURCE_BARRIER depthToSrv = MakeTransition(
            m_depth.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &depthToSrv);
    }

    // ── Pass 4：全屏深度/法线描边（Roberts Cross → 墨线 alpha 混合盖到 HDR 场景；随后由 TAA 抗锯齿）。
    //            植被 / 水面 / 云在它之后绘制，会自然覆盖落在它们背后的墨线，所以草簇与树冠不会被描成黑边 ──
    m_profiler.BeginPass(list, frameIndex, 4, "OUTLINE");
    m_postPass.RenderOutline(list, cbAddr, m_srvHeap, m_depthSrvIndex, m_outlineVisible ? 0.85f : 0.0f);
    m_profiler.EndPass(list, frameIndex, 4);

    // 主深度：PIXEL_SHADER_RESOURCE → DEPTH_WRITE（植被写主深度）
    {
        D3D12_RESOURCE_BARRIER depthToWrite = MakeTransition(
            m_depth.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        list->ResourceBarrier(1, &depthToWrite);
    }

    // ── Pass 5：植被（树/灌木/草簇/岩石，实例化 + 风场，与地形/道具共用主深度） ──
    m_profiler.BeginPass(list, frameIndex, 5, "VEG");
    m_vegetationPass.Render(list, cbAddr, rtv, dsv, m_vegetation, m_srvHeap, m_srvTableBase, m_width, m_height);
    m_profiler.EndPass(list, frameIndex, 5);

    // 主深度：DEPTH_WRITE → PIXEL_SHADER_RESOURCE（水面 Pass 要采样它做遮挡与水深）
    {
        D3D12_RESOURCE_BARRIER depthToSrv = MakeTransition(
            m_depth.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &depthToSrv);
    }

    // ── Pass 6：分层海水（全屏解析海面，alpha 混合到场景与后台缓冲） ──
    m_profiler.BeginPass(list, frameIndex, 6, "WATER");
    m_waterPass.Render(list, cbAddr, rtv, m_width, m_height, m_srvHeap, m_srvTableBase);
    m_profiler.EndPass(list, frameIndex, 6);

    // 主深度：PIXEL_SHADER_RESOURCE → DEPTH_WRITE（云团要深度测试，下一帧地形也要清深度）
    {
        D3D12_RESOURCE_BARRIER depthToWrite = MakeTransition(
            m_depth.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        list->ResourceBarrier(1, &depthToWrite);
    }

    // ── Pass 7：云团 billboard（每帧 42 顶点上传，深度测试、不写深度） ──
    m_profiler.BeginPass(list, frameIndex, 7, "CLOUD");
    {
        const D3D12_VERTEX_BUFFER_VIEW cloudVb =
            m_cloudPass.BuildBillboards(camPos, static_cast<float>(ctx.totalSeconds), slot.upload);
        m_cloudPass.Render(list, cbAddr, rtv, dsv, cloudVb, m_width, m_height);
    }
    m_profiler.EndPass(list, frameIndex, 7);

    // 主深度：DEPTH_WRITE → PIXEL_SHADER_RESOURCE（TAA / SSAO 采样深度重建世界点/法线）
    {
        D3D12_RESOURCE_BARRIER depthToSrv = MakeTransition(
            m_depth.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &depthToSrv);
    }

    // ── Pass 8：TAA（Halton 抖动投影 + 历史重投影 + 3×3 邻域 AABB clamp） ──
    m_profiler.BeginPass(list, frameIndex, 8, "TAA");
    m_postPass.RenderTaa(list, cbAddr, m_srvHeap, m_depthSrvIndex, taaReset);
    m_profiler.EndPass(list, frameIndex, 8);

    // ── Pass 9：SSAO（半分辨率 AO + 深度双边模糊） ──
    m_profiler.BeginPass(list, frameIndex, 9, "SSAO");
    m_postPass.RenderSsao(list, cbAddr, m_srvHeap, m_depthSrvIndex);
    m_profiler.EndPass(list, frameIndex, 9);

    // ── Pass 10：Bloom 金字塔（亮部预过滤 → 1/4、1/8、1/16 降采样 → 逐级上采样累加） ──
    m_profiler.BeginPass(list, frameIndex, 10, "BLOOM");
    m_postPass.RenderBloom(list, cbAddr, m_srvHeap);
    m_profiler.EndPass(list, frameIndex, 10);

    // ── Pass 11：合成（TAA 结果 × SSAO + Bloom → ACES）→ 后台缓冲 ──
    m_profiler.BeginPass(list, frameIndex, 11, "POST");
    m_postPass.RenderComposite(list, cbAddr, m_srvHeap, backRtv, m_width, m_height);
    m_postPass.RestoreTargets(list);   // 自持 RT 切回 RENDER_TARGET，供下一帧写入
    m_profiler.EndPass(list, frameIndex, 11);

    // 主深度：PIXEL_SHADER_RESOURCE → DEPTH_WRITE（下一帧地形要清深度）
    {
        D3D12_RESOURCE_BARRIER depthToWrite = MakeTransition(
            m_depth.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        list->ResourceBarrier(1, &depthToWrite);
    }

    // ── Pass 12：HUD（直接画在已色调映射的后台缓冲上，不经 HDR/TAA/Bloom） ──
    m_profiler.BeginPass(list, frameIndex, 12, "HUD");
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
            m_navOverlay.Build(nav, m_navEvents.data(), static_cast<uint32_t>(m_navEvents.size()), roam);
            m_navOverlay.Render(list, slot.upload, m_srvHeap, m_width, m_height);
        }
        m_navEvents.clear();   // 本帧事件只消费一次（横幅队列在 NavOverlay 内）
    }
    m_profiler.EndPass(list, frameIndex, 12);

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
    const uint32_t hudDc = m_hudVisible ? 1u : 0u;   // 调试面板收起（--demo-ui 默认）时 HUD 不提交绘制
    const uint32_t dcCount = 3u + 3u * vegShadowKinds + 3u * propMeshes + 1u + 1u + vegKinds +
                             (m_props.ContactIndexCount() > 0 ? 1u : 0u) + propMeshes + propOutline + 1u + 1u + postDc +
                             hudDc + m_navOverlay.LastFrameDrawCalls();
    std::snprintf(buf, sizeof(buf), UiText::HudTris,
                  terrainTris + vegTris + propTris + propExtraTris + cloudTris + postTris + hudTris, terrainTris,
                  vegTris, propTris, dcCount);
    m_hudData.lines.push_back({buf, 0xFFBFF0FFu});

    std::snprintf(buf, sizeof(buf), UiText::HudPost, m_taaEnabled ? UiText::On : UiText::Off,
                  m_ssaoEnabled ? UiText::On : UiText::Off, m_bloomEnabled ? UiText::On : UiText::Off);
    m_hudData.lines.push_back({buf, 0xFFFFF2C4u});

    std::snprintf(buf, sizeof(buf), UiText::HudVeg, m_vegetation.InstanceCount(VegKind::Tree),
                  m_vegetation.InstanceCount(VegKind::Bush), m_vegetation.InstanceCount(VegKind::Rock),
                  m_vegetation.InstanceCount(VegKind::Grass));
    m_hudData.lines.push_back({buf, 0xFF9AE6B4u});

    std::snprintf(buf, sizeof(buf), UiText::HudProp, m_props.InstanceTotal(), propMeshes, m_props.BoatCount(),
                  m_outlineVisible ? UiText::On : UiText::Off);
    m_hudData.lines.push_back({buf, 0xFF9AE6B4u});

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
