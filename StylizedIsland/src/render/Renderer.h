#pragma once
// 渲染器：持有全部 GPU 资源，编排每帧 Pass，并负责设备丢失后的整体重建。
// M5 / M5b 内容：CSM 阴影(地形+植被+道具) → 天空(云穹) → 地形(水下焦散) → 道具(地标/建筑/小帆船 + 接触阴影 + 细描边)
//          → 全屏深度/法线描边（此刻深度只有地形+道具，草/树不会被描黑） → 植被(树/灌木/草/岩，实例化+风场)
//          → 海水 → 云团（以上全部画到 HDR 场景缓冲 RGBA16F，投影带 TAA 亚像素抖动）
//          → TAA(Halton 抖动+重投影+邻域 clamp) → SSAO(半分辨率)
//          → Bloom(4 级金字塔，读 TAA 结果) → 合成 + ACES 色调映射 → HUD
#include <string>
#include <vector>

#include "audio/Audio.h"
#include "core/CommandQueue.h"
#include "core/D3D12Common.h"
#include "core/DescriptorHeap.h"
#include "core/Device.h"
#include "core/FrameResources.h"
#include "core/ShaderCompiler.h"
#include "core/SwapChain.h"
#include "core/Uploader.h"
#include "passes/CloudPass.h"
#include "passes/CollectiblePass.h"
#include "passes/DebrisPass.h"
#include "passes/PostPass.h"
#include "passes/PropPass.h"
#include "passes/ShadowPass.h"
#include "passes/SkyPass.h"
#include "passes/TerrainPass.h"
#include "passes/VegetationPass.h"
#include "passes/WaterPass.h"
#include "render/FrameConstants.h"
#include "render/GpuProfiler.h"
#include "scene/Camera.h"
#include "scene/Props.h"
#include "scene/Terrain.h"
#include "scene/Vegetation.h"
#include "shading/RampBaker.h"
#include "ui/Hud.h"
#include "ui/NavOverlay.h"

#include "gameplay/GameSession.h"  // A-01：GameSession 空壳（成员值类型，需完整定义）
#include "world/WorldRuntime.h"    // P1 V-07：世界运行时（岛数据 / 海图 / 交互物）

namespace si {

class Input;

// M8+ 启动开关（A-01 预留；main.cpp 解析命令行后注入）
struct GameLaunchConfig {
    bool demoNav = false;    // --demo-nav：假位姿驱动 Follow 相机（A-03）
    bool demoUi = false;     // --demo-ui：C 用假数据画导航层
    int island = 1;          // --island=N：目标岛 id（A-08 接线）
    int style = 0;          // --style=N：风格包索引（B-04 / A-08 接线）
    bool startOnBoat = false;// --start=boat：出生在船上（A-07 接线）
    // V-27：离线性能回归 / 截帧（默认全关，不影响正常启动）
    bool bench = false;          // --bench：固定机位 + 关 vsync，跑 N 帧统计逐 Pass 中位数
    bool benchSweep = false;     // --bench-sweep：一次进程内跑 O/B/N/T 16 种组合
    int benchView = 0;           // --bench-view=0..4（0 角色脚下 / 1 鸟居 / 2 远景 / 3 海面 / 4 天空）
    int benchFrames = 240;       // --bench-frames=N：每组合采样帧数
    int benchWarmup = 90;        // --bench-warmup=N：每组合预热帧数
    int benchVsync = -1;         // --bench-vsync=0|1：默认 -1 = 关闭
    // 分辨率适配复测：--resize=WxH 覆盖初始客户区（默认 1920×1080，超出工作区时由系统钳制）。
    // 用于在 1080p 屏幕上验证 720p / 4:3 等窗口尺寸下的缩放与 HUD 布局，不改任何渲染逻辑。
    int windowWidth = 1920;
    int windowHeight = 1080;
};

// 每帧由主循环填充
struct FrameContext {
    double cpuMs = 0.0;
    double fps = 0.0;
    double totalSeconds = 0.0;
    float deltaSeconds = 1.0f / 60.0f;
    const Input* input = nullptr;
};

class Renderer {
public:
    static constexpr uint32_t kFrameCount = 3;

    void Init(HWND hwnd, uint32_t width, uint32_t height);
    void Shutdown();

    // 交换链尺寸变化（WM_SIZE/拖动结束）
    void Resize(uint32_t width, uint32_t height);

    // 每帧调用
    void Frame(const FrameContext& ctx);

    // M8+ 启动开关注入（A-01；真实玩法默认 Follow 相机，漫游镜头 Tab 进 Orbit）
    void SetLaunchConfig(const GameLaunchConfig& cfg) { m_launch = cfg; }

    // 设备丢失：重建全部 GPU 侧对象（CPU 侧地形数据 / 着色器编译器保留）
    void HandleDeviceLost();
    // M7 演练：直接走与真实设备丢失相同的 GPU 重建路径（不依赖真的把设备弄丢）；F9 / --test-device-lost 调用
    void DrillDeviceLost();

    // ── M8+ 预留调用点（A-01 空壳声明，当前不生效） ──
    // 后续 CP 由 A 在 main.cpp/Frame 内接线：
    //   GameSession m_game;            // 玩法状态机（A-04/A-05/A-07）
    //   WorldRuntime* m_world = null;  // B 的世界数据（B-01/B-07）
    //   NavOverlay* m_navOverlay = null;// C 的导航层（C-01）
    //   void ActivateIsland(uint32_t id);  // A-08 多岛切换
    const GameLaunchConfig& LaunchConfig() const { return m_launch; }

    // 批次2 复测：--auto-walk 实机自动行走用的只读访问（不参与渲染 / 玩法逻辑）
    const GameSession& Session() const { return m_gameSession; }
    const WorldRuntime& WorldRef() const { return m_world; }

    void ToggleHud() { m_hudVisible = !m_hudVisible; }
    bool HudVisible() const { return m_hudVisible; }
    void ToggleVsync() { m_vsync = !m_vsync; }
    bool Vsync() const { return m_vsync; }
    void ToggleOutline() { m_outlineVisible = !m_outlineVisible; }
    bool OutlineVisible() const { return m_outlineVisible; }
    void ToggleBloom() { m_bloomEnabled = !m_bloomEnabled; }
    bool BloomEnabled() const { return m_bloomEnabled; }
    void ToggleSsao() { m_ssaoEnabled = !m_ssaoEnabled; }
    bool SsaoEnabled() const { return m_ssaoEnabled; }
    void ToggleTaa() {
        m_taaEnabled = !m_taaEnabled;
        m_taaHistoryValid = false;   // 重新开启时丢掉旧历史，避免残影
    }
    bool TaaEnabled() const { return m_taaEnabled; }

    // 路线 C（导航叠层）数据源开关：--demo-ui 时由 NavOverlay 自产假位姿/假事件驱动罗盘/提示/海图；
    // 关闭时（默认）不调用叠层、画面与 M7 完全一致（真实位姿/事件由 A 在 GameSession 落地后填入 m_navState）
    // 开启时默认把左上角调试面板收起（正常游戏画面，罗盘贴顶居中）；F1 仍可随时展开调试面板（罗盘自动下移让位）
    void SetDemoUi(bool on) {
        m_demoUi = on;
        if (on) m_hudVisible = false;
    }
    bool DemoUi() const { return m_demoUi; }
    // Esc 分层返回（P0.5 三层）：海图打开 → 先关图；否则在漫游镜头 → 先退漫游；否则返回 false（主循环退出）
    // [A 接线点] main.cpp 里：if (input.WasPressed(VK_ESCAPE) && !renderer.HandleBack()) window.RequestQuit();
    bool HandleBack();

    // 路线 C（P0 V-01/V-02）：叠层始终渲染；--demo-ui 只决定数据源（假位姿/假事件）还是 GameSession 真实数据。
    // 海图打开时要求自由光标（main.cpp 每帧 window.SetCaptureEnabled(!renderer.WantsFreeCursor())）：
    // 真实模式与假数据模式同源（实时读 GameSession::MapOpen() / demo 的 nav.mapOpen）
    bool IsMapOpen() const { return m_demoUi ? m_navState.mapOpen : m_gameSession.MapOpen(); }
    bool WantsFreeCursor() const { return IsMapOpen(); }
    // 原神式鼠标自由视角：游玩态（非海图 / 非漫游）持续捕获并隐藏光标，鼠标移动直接转镜头；
    // 海图打开（点图钉/拖图）与 Tab 漫游（拖拽 Orbit）需要自由光标 → 释放。主循环每帧同步到 Window。
    bool WantsMouseLook() const { return !IsMapOpen() && !m_gameSession.RoamMode(); }

    uint32_t FrameIndex() const { return m_frameCounter % kFrameCount; }
    const std::wstring& AdapterName() const { return m_device.AdapterName(); }
    bool DebugLayerEnabled() const { return m_device.DebugLayerEnabled(); }

    // V-27：性能回归（--bench）——主循环用它判断何时收工
    bool BenchActive() const { return m_bench; }
    bool BenchFinished() const { return m_benchDone; }
    const std::string& BenchReport() const { return m_benchReport; }

private:
    void CreateDeviceSide();
    void CreateSwapChainSide();
    void CreateSceneResources();
    void DestroySceneResources(bool waitForGpu);
    void DestroySwapChainSide(bool waitForGpu);

    void CreateDepthTarget();
    void DestroyDepthTarget();

    // 初始化时按固定太阳方位/高度算一次太阳方向与天空色板；V-29 起每帧按流程阶段缓动后再算
    void RecomputeSun();
    // P4 V-29：太阳时段随流程推进（开场上午 → 逐段缓降 → 登顶结算黄金时刻），指数缓动不跳变
    void UpdateSunStage(float deltaSeconds);
    // 设备丢失 / 演练共用的 GPU 重建流程（Destroy → Create 设备、队列、交换链、全部场景资源）
    // waitForGpu：真实设备丢失时为 false（不能等已死的 GPU）；演练时设备还活着 → true（先等 GPU 用完资源再销毁）
    void RebuildGpuResources(bool waitForGpu);

    void ComposeHudData(double cpuMs, double fps, double totalSeconds);
    static std::string Narrow(const std::wstring& text);

    // ── V-27 性能回归 / 截帧 ──
    void BenchSetConfig(uint32_t config);     // 应用 O/B/N/T 组合并清空采样
    void BenchApplyView();                    // 固定机位（角色脚下 / 鸟居 / 远景 / 海面 / 天空）
    void BenchTick(uint32_t frameIndex);      // 读回逐 Pass 时间并按组合累计
    void BenchFinish();                       // 汇总中位数并写 bench_report.txt
    // P2 V-14/V-15：流程演出的机位（开场推镜 / 登顶环绕 / 面板关闭后的收束）——纯函数，
    // 由 GameSession 的流程状态（IntroActive / Cine / CineSeconds）与当前 Follow 机位算出
    struct CineCamPose {
        DirectX::XMFLOAT3 eye{};
        DirectX::XMFLOAT3 target{};
    };
    CineCamPose ComputeCinePose() const;
    // 把机位（eye + target）喂给相机（换算成轨道参数；与 Follow/漫游同一套渲染数学）
    void ApplyCinePose(const CineCamPose& pose);

    HWND m_hwnd = nullptr;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    bool m_vsync = true;
    bool m_hudVisible = true;
    bool m_outlineVisible = true;
    bool m_bloomEnabled = true;
    bool m_ssaoEnabled = true;
    bool m_taaEnabled = true;
    bool m_taaHistoryValid = false;   // 上一帧是否留下可用的 TAA 历史
    uint64_t m_frameCounter = 0;
    bool m_terrainGenerated = false;
    bool m_vegetationGenerated = false;
    bool m_propsGenerated = false;

    // GPU 侧对象
    Device m_device;
    CommandQueue m_queue;
    SwapChain m_swapChain;
    FrameResources m_frames;
    DescriptorHeap m_srvHeap;   // shader-visible：字体 / splat / ramp / 阴影 / 主深度
    DescriptorHeap m_dsvHeap;   // 主深度缓冲 DSV
    ComPtr<ID3D12Resource> m_depth;  // R32_TYPELESS：DSV=D32_FLOAT，SRV=R32_FLOAT（水面读深度）
    Uploader m_uploader;
    GpuProfiler m_profiler;
    Hud m_hud;
    // 路线 C：导航叠层（罗盘 / 提示 / 海图 / 迷雾）。随 Renderer 一起创建与设备重建销毁
    NavOverlay m_navOverlay;
    NavState m_navState{};                // 每帧给 NavOverlay 的输入（A 填真实数据 / --demo-ui 由假数据源填）
    std::vector<WorldEvent> m_navEvents;  // 本帧世界事件（A 从 WorldRuntime::Events 转交 / 假数据源产生）
    bool m_demoUi = false;
    // 路线 C-06：音效占位（XAudio2 → winmm → 静默；与 GPU 资源无关，设备重建不需要重建它）
    Audio m_audio;

    // 场景
    Camera m_camera;
    Terrain m_terrain;
    Vegetation m_vegetation;
    Props m_props;
    RampBaker m_ramp;
    ShadowPass m_shadowPass;
    SkyPass m_skyPass;
    TerrainPass m_terrainPass;
    VegetationPass m_vegetationPass;
    PropPass m_propPass;
    DebrisPass m_debrisPass;   // P1 V-08 收尾：击碎岩石的碎石 + 尘土粒子（无粒子时不提交 Draw）
    CollectiblePass m_collectibles;   // P1 V-16：8 个收集点的低模小物件（悬浮自转 / 拾取缩没）
    WaterPass m_waterPass;
    CloudPass m_cloudPass;
    PostPass m_postPass;
    uint32_t m_srvTableBase = 0;   // 连续 4 张 SRV 的起始索引：splat / ramp / shadow / depth
    uint32_t m_depthSrvIndex = 0;  // 主深度 SRV（= m_srvTableBase + 3）

    // TAA：上一帧未抖动 viewProj 与抖动偏移（NDC），供本帧历史重投影 / 判断相机是否移动
    DirectX::XMFLOAT4X4 m_prevViewProj{};
    float m_prevJitterX = 0.0f;
    float m_prevJitterY = 0.0f;
    uint32_t m_taaPhase = 0;   // Halton 相位：仅在相机运动时推进，静止时冻结（否则静止画面会 ±0.5 px 微抖）

    // M7：HUD 显示的显存读数（MB，每 0.5 s 查一次 DXGI QueryVideoMemoryInfo；-1 = 不可用）
    int m_vramMB = -1;
    double m_vramQuerySeconds = -1e9;

    // 太阳 / 天空（显示色，非物理单位）
    // 批次7：太阳由 UpdateSunStage 按真实时间做慢速昼夜循环（m_daySeconds 为本次运行累计秒数，720 s 一循环）
    float m_sunAzimuth = 0.72f;    // 弧度
    float m_sunElevation = 0.74f;  // 弧度（≈42°）
    float m_daySeconds = 0.0f;     // 昼夜循环累计时间（独立于玩家进度/流程阶段）
    DirectX::XMFLOAT3 m_sunDir{0.0f, 1.0f, 0.0f};
    DirectX::XMFLOAT4 m_sunColor{1.0f, 0.97f, 0.88f, 1.0f};
    DirectX::XMFLOAT4 m_skyTop{0.16f, 0.52f, 0.92f, 1.0f};
    DirectX::XMFLOAT4 m_skyHorizon{0.72f, 0.90f, 0.98f, 1.0f};
    DirectX::XMFLOAT4 m_ambientTint{0.40f, 0.47f, 0.72f, 0.6f};

    // M8+ 启动开关（A-01 预留；默认仍走 Orbit）
    GameLaunchConfig m_launch{};

    // 玩法状态机（A-01；A-04/A-05/A-07 已接角色/船/上下船）
    GameSession m_gameSession;
    WorldRuntime m_world;                        // P1 V-07：世界运行时（加载 island ini → 海图/交互物）
    bool m_worldReady = false;                   // 岛数据已载入且 BuildIslandCpu 完成
    GameMode m_prevGameMode = GameMode::OnFoot;   // P0 V-06：原 static 局部，改成员避免跨 Renderer 实例残留
    bool m_prevRoam = false;                     // P0.5：上一帧是否漫游（检测进出边沿，避免每帧重入相机）
    bool m_prevCine = false;                     // P2 V-14/V-15：上一帧是否在流程演出（结束边沿拨回 Follow）

    // CPU 侧对象（设备丢失后仍可复用）
    ShaderCompiler m_compiler;
    bool m_compilerReady = false;

    HudData m_hudData;

    // ── V-27 性能回归 / 截帧状态 ──
    bool m_bench = false;
    bool m_benchSweep = false;
    bool m_benchDone = false;
    uint32_t m_benchConfig = 0;        // 当前 O/B/N/T 组合（bit0..3）
    uint32_t m_benchFrameNo = 0;       // 当前组合已渲染帧数
    uint32_t m_benchCollected = 0;     // 当前组合已采集帧数
    std::vector<float> m_benchPass[16];          // [pass] 采样
    std::vector<float> m_benchTotals;            // 整帧（逐 Pass 之和）采样
    std::vector<float> m_benchWall;              // 墙钟帧间隔采样（含提交/呈现）
    double m_benchLastTick = 0.0;
    std::string m_benchReport;
};

}  // namespace si
