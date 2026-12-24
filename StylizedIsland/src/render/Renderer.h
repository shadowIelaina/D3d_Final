#pragma once
// 渲染器：持有全部 GPU 资源，编排每帧 Pass，并负责设备丢失后的整体重建。
// M5 / M5b 内容：CSM 阴影(地形+植被+道具) → 天空(云穹) → 地形(水下焦散) → 道具(地标/建筑/小帆船 + 接触阴影 + 细描边)
//          → 全屏深度/法线描边（此刻深度只有地形+道具，草/树不会被描黑） → 植被(树/灌木/草/岩，实例化+风场)
//          → 海水 → 云团（以上全部画到 HDR 场景缓冲 RGBA16F，投影带 TAA 亚像素抖动）
//          → TAA(Halton 抖动+重投影+邻域 clamp) → SSAO(半分辨率)
//          → Bloom(4 级金字塔，读 TAA 结果) → 合成 + ACES 色调映射 → HUD
#include <string>

#include "core/CommandQueue.h"
#include "core/D3D12Common.h"
#include "core/DescriptorHeap.h"
#include "core/Device.h"
#include "core/FrameResources.h"
#include "core/ShaderCompiler.h"
#include "core/SwapChain.h"
#include "core/Uploader.h"
#include "passes/CloudPass.h"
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
#include "ui/TuningPanel.h"

namespace si {

class Input;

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

    // 设备丢失：重建全部 GPU 侧对象（CPU 侧地形数据 / 着色器编译器保留）
    void HandleDeviceLost();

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
    // M6：调参面板（P 键开关；面板打开时 Tab/方向键/R/F5/F6/F7 由 TuningPanel 接管）
    void ToggleTuningPanel() { m_tuning.Toggle(); }
    bool TuningOpen() const { return m_tuning.Open(); }

    uint32_t FrameIndex() const { return m_frameCounter % kFrameCount; }
    const std::wstring& AdapterName() const { return m_device.AdapterName(); }
    bool DebugLayerEnabled() const { return m_device.DebugLayerEnabled(); }

private:
    void CreateDeviceSide();
    void CreateSwapChainSide();
    void CreateSceneResources();
    void DestroySceneResources(bool waitForGpu);
    void DestroySwapChainSide(bool waitForGpu);

    void CreateDepthTarget();
    void DestroyDepthTarget();

    // 由方向键微调太阳（仅调参面板关闭时）；1/2/3 时段预设与调参面板输入在 Frame 里统一处理
    void UpdateSun(const Input& input, float deltaSeconds);
    // 按当前调参（太阳角 / 色板 / 天空饱和 / 阳光与环境光倍率）重算派生颜色
    void RecomputeSun();

    void ComposeHudData(double cpuMs, double fps, double totalSeconds);
    static std::string Narrow(const std::wstring& text);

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
    WaterPass m_waterPass;
    CloudPass m_cloudPass;
    PostPass m_postPass;
    uint32_t m_srvTableBase = 0;   // 连续 4 张 SRV 的起始索引：splat / ramp / shadow / depth
    uint32_t m_depthSrvIndex = 0;  // 主深度 SRV（= m_srvTableBase + 3）

    // TAA：上一帧未抖动 viewProj 与抖动偏移（NDC），供本帧历史重投影
    DirectX::XMFLOAT4X4 m_prevViewProj{};
    float m_prevJitterX = 0.0f;
    float m_prevJitterY = 0.0f;

    // M6 调参：面板参数（太阳角/色板/Cel/雾/风/后处理/水面）+ 导航状态
    TuningPanel m_tuning;

    // 太阳 / 天空（由 RecomputeSun 按 m_tuning.Params() 派生；显示色，非物理单位）
    DirectX::XMFLOAT3 m_sunDir{0.0f, 1.0f, 0.0f};
    DirectX::XMFLOAT4 m_sunColor{1.0f, 0.97f, 0.88f, 1.0f};
    DirectX::XMFLOAT4 m_skyTop{0.16f, 0.52f, 0.92f, 1.0f};
    DirectX::XMFLOAT4 m_skyHorizon{0.72f, 0.90f, 0.98f, 1.0f};
    DirectX::XMFLOAT4 m_ambientTint{0.40f, 0.47f, 0.72f, 0.6f};

    // CPU 侧对象（设备丢失后仍可复用）
    ShaderCompiler m_compiler;
    bool m_compilerReady = false;

    HudData m_hudData;
};

}  // namespace si
