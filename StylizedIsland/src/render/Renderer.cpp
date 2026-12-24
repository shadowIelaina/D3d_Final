#include "render/Renderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "core/Input.h"
#include "core/Log.h"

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

// M6 调参预设文件：放在 exe 同级（bin/tuning_preset.txt）
std::wstring ResolvePresetPath() {
    wchar_t exePath[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (len > 0) return (std::filesystem::path(exePath).parent_path() / L"tuning_preset.txt").wstring();
    return L"tuning_preset.txt";
}

// 调参面板的 Cel 字段 → RampBaker 的烘焙参数
CelRampParams CelFromTuning(const TuningParams& p) {
    CelRampParams cel;
    cel.steps = std::clamp(static_cast<int>(std::lround(p.celSteps)), 2, 5);
    cel.softness = p.celSoftness;
    cel.floor = p.celFloor;
    return cel;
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

    // 地形 CPU 生成只做一次（设备丢失后直接复用）
    if (!m_terrainGenerated) {
        m_terrain.Generate(kTerrainSeed);
        m_terrainGenerated = true;
    }
    // 植被网格 + 散布依赖地形数据，同样只生成一次
    if (!m_vegetationGenerated) {
        m_vegetation.Generate(m_terrain, kTerrainSeed);
        m_vegetationGenerated = true;
    }
    // 道具：读 assets/props.siprop（离线烘焙）并按地形/植被摆放，只做一次
    if (!m_propsGenerated) {
        if (m_props.Load(ResolveAssetRoot() + L"/props.siprop")) {
            m_props.Place(m_terrain, m_vegetation, kTerrainSeed);
        }
        m_propsGenerated = true;
    }

    m_camera.Reset();
    m_tuning.SetPresetPath(ResolvePresetPath());
    RecomputeSun();

    CreateDeviceSide();
    CreateSwapChainSide();

    LogInfo("渲染器初始化完成: %ux%u, %u 帧环形缓冲", m_width, m_height, kFrameCount);
    LogInfo("M6 调参面板就绪（P 开关），预设文件: %ls", m_tuning.PresetPath().c_str());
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

    CreateSceneResources();

    m_frameCounter = 0;
    m_taaHistoryValid = false;
    m_prevJitterX = 0.0f;
    m_prevJitterY = 0.0f;
}

void Renderer::CreateSceneResources() {
    // 四张连续 SRV：splat(t0) / ramp(t1) / 阴影数组(t2) / 主深度(t3)
    m_srvTableBase = m_srvHeap.Allocate(4);
    m_depthSrvIndex = m_srvTableBase + 3;
    m_terrain.CreateGpu(m_device.Get(), m_srvHeap, m_uploader, m_srvTableBase + 0);
    m_ramp.Create(m_device.Get(), m_uploader, m_srvHeap, m_srvTableBase + 1);
    // M6：设备重建 / 初始化时把当前调参的 Cel 曲线烘进 LUT（默认参数与旧版逐字节一致，跳过重烘）
    {
        const CelRampParams cel = CelFromTuning(m_tuning.Params());
        if (cel != CelRampParams{}) m_ramp.Rebuild(m_device.Get(), m_uploader, cel);
    }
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

void Renderer::HandleDeviceLost() {
    LogWarn("检测到设备丢失，开始重建 GPU 资源...");
    try {
        DestroySwapChainSide(false);  // 设备已丢失，不能再等 GPU
        m_uploader.Destroy();
        m_queue.Destroy();
        m_device.Destroy();

        m_device.Create();
        m_compiler.SetDeviceProfiles(m_device.VsProfile(), m_device.PsProfile());
        m_queue.Create(m_device.Get());
        m_uploader.Create(m_device, m_queue);
        CreateSwapChainSide();

        LogInfo("设备重建完成，已恢复渲染");
    } catch (const std::exception& e) {
        LogError("设备重建失败: %s", e.what());
        throw;
    }
}

std::string Renderer::Narrow(const std::wstring& text) {
    std::string out;
    out.reserve(text.size());
    for (wchar_t c : text) out += (c < 0x80) ? static_cast<char>(c) : '?';
    return out;
}

// ─────────────────────────────────────────────────────────────
// 太阳 / 天空色板（显示色，直接写入 8bit 后台缓冲）
// M6：基准色仍由太阳高度派生（与 M5b 相同的公式）；再叠调参面板的「色板 / 天空饱和 / 环境光倍率」。
// 默认参数（CLEAR / 1.0 / 1.0）时每一步都是恒等运算，结果与 M5b 完全一致。
// ─────────────────────────────────────────────────────────────
void Renderer::RecomputeSun() {
    const TuningParams& tp = m_tuning.Params();
    constexpr float kDegToRad = 3.14159265f / 180.0f;
    const float az = tp.sunAzimuth * kDegToRad;
    const float el = tp.sunElevation * kDegToRad;
    const float ce = std::cos(el);
    const float se = std::sin(el);
    m_sunDir = XMFLOAT3(ce * std::sin(az), se, ce * std::cos(az));

    // 高度决定色温：低角度暖金，高角度亮白
    const float t = Smooth01((el - 0.10f) / 1.05f);
    XMFLOAT4 sun(1.0f, 0.70f + 0.26f * t, 0.42f + 0.44f * t, 0.30f + 0.20f * t);
    // 天空色板：按日照强度（day）在「暖金地平线」与「骨白偏蓝晴空」之间插值
    // （不再用地平线暖米色常量，否则默认低仰角天空带会发灰发青）
    const float day = Smooth01((el - 0.30f) / 0.45f);
    XMFLOAT4 top(0.13f, 0.40f + 0.10f * day, 0.72f + 0.18f * day, 1.0f);
    XMFLOAT4 hor(0.99f - 0.34f * day, 0.84f - 0.02f * day, 0.68f + 0.30f * day, 1.0f);
    XMFLOAT4 amb(0.40f, 0.47f, 0.72f, 0.75f - 0.22f * t);

    // 朝目标色混合（k = 混合比例）；s=1 时饱和度为恒等
    auto mix3 = [](float& a, float b, float k) { a = a + (b - a) * k; };
    auto sat3 = [](XMFLOAT4& c, float s) {
        if (std::fabs(s - 1.0f) < 1e-5f) return;
        const float l = 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
        c.x = l + (c.x - l) * s;
        c.y = l + (c.y - l) * s;
        c.z = l + (c.z - l) * s;
    };

    // M6 色板（0 CLEAR 不改动基色）
    switch (tp.palette) {
        case 1:  // VIVID：更饱和的海天 + 偏青地平线
            sat3(top, 1.28f);
            sat3(hor, 1.28f);
            mix3(hor.x, 0.60f, 0.35f);
            mix3(hor.y, 0.89f, 0.35f);
            mix3(hor.z, 1.00f, 0.35f);
            break;
        case 2:  // PASTEL：低饱和淡彩
            sat3(top, 0.72f);
            sat3(hor, 0.72f);
            mix3(top.x, 0.45f, 0.35f);
            mix3(top.y, 0.72f, 0.35f);
            mix3(top.z, 0.95f, 0.35f);
            mix3(hor.x, 0.90f, 0.45f);
            mix3(hor.y, 0.95f, 0.45f);
            mix3(hor.z, 0.99f, 0.45f);
            mix3(sun.x, 1.00f, 0.35f);
            mix3(sun.y, 0.93f, 0.35f);
            mix3(sun.z, 0.85f, 0.35f);
            break;
        case 3:  // GOLDEN：金色地平线 + 琥珀阳光
            mix3(top.x, 0.16f, 0.45f);
            mix3(top.y, 0.30f, 0.45f);
            mix3(top.z, 0.62f, 0.45f);
            mix3(hor.x, 1.00f, 0.65f);
            mix3(hor.y, 0.74f, 0.65f);
            mix3(hor.z, 0.46f, 0.65f);
            mix3(sun.x, 1.00f, 0.70f);
            mix3(sun.y, 0.75f, 0.70f);
            mix3(sun.z, 0.44f, 0.70f);
            sat3(top, 1.12f);
            sat3(hor, 1.12f);
            break;
        case 4:  // TWILIGHT：紫蓝暮色 + 粉橙地平线
            mix3(top.x, 0.14f, 0.65f);
            mix3(top.y, 0.16f, 0.65f);
            mix3(top.z, 0.42f, 0.65f);
            mix3(hor.x, 0.95f, 0.60f);
            mix3(hor.y, 0.52f, 0.60f);
            mix3(hor.z, 0.66f, 0.60f);
            mix3(sun.x, 1.00f, 0.55f);
            mix3(sun.y, 0.56f, 0.55f);
            mix3(sun.z, 0.48f, 0.55f);
            mix3(amb.x, 0.42f, 0.50f);
            mix3(amb.y, 0.36f, 0.50f);
            mix3(amb.z, 0.66f, 0.50f);
            break;
        default:
            break;
    }

    // 天空饱和度倍率（默认 1.0 恒等）
    sat3(top, tp.skySat);
    sat3(hor, tp.skySat);
    // 环境光强度倍率（sunColor.a 是环境光强度；默认 1.0 恒等）；阳光强度倍率在 Frame 里写进 sunDirection.w
    sun.w = std::clamp(sun.w * tp.ambient, 0.0f, 3.0f);

    m_sunColor = sun;
    m_skyTop = top;
    m_skyHorizon = hor;
    m_ambientTint = amb;
}

void Renderer::UpdateSun(const Input& input, float deltaSeconds) {
    // M6：调参面板打开时方向键归面板导航（选行/调值），这里不动太阳；面板关闭时保持原来的手感
    if (m_tuning.Open()) return;
    TuningParams& tp = m_tuning.MutableParams();
    const float rate = 0.55f * deltaSeconds * 57.29578f;   // 原 0.55 rad/s → 度/秒
    if (input.IsDown(VK_LEFT)) tp.sunAzimuth = std::fmod(tp.sunAzimuth - rate + 3600.0f, 360.0f);
    if (input.IsDown(VK_RIGHT)) tp.sunAzimuth = std::fmod(tp.sunAzimuth + rate, 360.0f);
    if (input.IsDown(VK_UP)) tp.sunElevation = std::clamp(tp.sunElevation + rate * 0.7f, 6.0f, 74.0f);
    if (input.IsDown(VK_DOWN)) tp.sunElevation = std::clamp(tp.sunElevation - rate * 0.7f, 6.0f, 74.0f);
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

    // 4) 输入 → 相机 / 调参面板 / 太阳
    const float aspect = static_cast<float>(m_width) / static_cast<float>(m_height);
    // M6：`R` 键——面板关闭时重置相机；面板打开时由 TuningPanel 用作"复位当前项"
    if (!m_tuning.Open() && ctx.input->WasPressed('R')) m_camera.Reset();
    m_camera.Update(*ctx.input, ctx.deltaSeconds, aspect);

    // M6 调参面板：Tab 翻页 / 上下选行 / 左右调值 / R 复位当前项 / F5 存 / F6 读 / F7 全复位
    const TuningPanel::Delta tuningDelta = m_tuning.Update(*ctx.input, ctx.deltaSeconds);
    // 1/2/3 时段预设（晨 / 午 / 黄昏）：面板开关状态都可用
    if (ctx.input->WasPressed('1')) m_tuning.ApplyTimePreset(0);
    if (ctx.input->WasPressed('2')) m_tuning.ApplyTimePreset(1);
    if (ctx.input->WasPressed('3')) m_tuning.ApplyTimePreset(2);
    UpdateSun(*ctx.input, ctx.deltaSeconds);
    const TuningParams& tuning = m_tuning.Params();

    // Cel 参数变化 → 重烘 Ramp LUT 第 0 行（内部会 Flush 等 GPU 完成，必须在本帧命令录制之前）
    if (tuningDelta.celChanged) {
        m_ramp.Rebuild(m_device.Get(), m_uploader, CelFromTuning(tuning));
    }
    // 按当前调参重算太阳方向 / 色温 / 天空色板（每帧一次，开销可忽略）
    RecomputeSun();

    // 4.5) M5b TAA：Halton(2,3) 亚像素抖动（NDC，±0.5 px）加到投影矩阵上；关闭时抖动为 0 且重置历史
    constexpr uint32_t kTaaPhases = 16;
    const bool taaReset = !m_taaEnabled || !m_taaHistoryValid;
    const uint32_t taaPhase = m_taaEnabled ? static_cast<uint32_t>(m_frameCounter % kTaaPhases) : 0u;
    float jitterX = 0.0f;
    float jitterY = 0.0f;
    if (m_taaEnabled) {
        jitterX = (Halton(taaPhase + 1u, 2u) - 0.5f) * 2.0f / static_cast<float>(m_width);
        jitterY = (Halton(taaPhase + 1u, 3u) - 0.5f) * 2.0f / static_cast<float>(m_height);
    }
    m_camera.SetJitter(jitterX, jitterY);

    // 5) 组装每帧常量
    PerFrameConstants pfc{};
    const XMFLOAT3 camPos = m_camera.Position();
    const XMMATRIX viewProjNoJitter = m_camera.ViewProjNoJitter();
    {
        const XMMATRIX viewProj = m_camera.ViewProj();
        const XMMATRIX invViewProj = XMMatrixInverse(nullptr, viewProj);
        XMStoreFloat4x4(&pfc.viewProj, viewProj);
        XMStoreFloat4x4(&pfc.invViewProj, invViewProj);

        // TAA 历史重投影用上一帧未抖动 viewProj + 上一帧抖动偏移；写入后记录本帧状态供下一帧用
        pfc.prevViewProj = m_prevViewProj;
        pfc.taaParams = XMFLOAT4(tuning.taaWeight, taaReset ? 0.0f : 1.0f, jitterX, jitterY);
        pfc.taaParams2 = XMFLOAT4(m_prevJitterX, m_prevJitterY, m_taaEnabled ? 1.0f : 0.0f, 0.0f);
        XMStoreFloat4x4(&m_prevViewProj, viewProjNoJitter);
        m_prevJitterX = jitterX;
        m_prevJitterY = jitterY;
        m_taaHistoryValid = m_taaEnabled;

        pfc.cameraPosition = XMFLOAT4(camPos.x, camPos.y, camPos.z, static_cast<float>(ctx.totalSeconds));
        pfc.sunDirection = XMFLOAT4(m_sunDir.x, m_sunDir.y, m_sunDir.z, tuning.sunGain);   // w = 阳光强度倍率
        pfc.sunColor = m_sunColor;                                                         // a = 环境光强度
        pfc.skyTop = m_skyTop;
        pfc.skyHorizon = m_skyHorizon;
        pfc.ambientTint = m_ambientTint;
        pfc.shadowParams = XMFLOAT4(static_cast<float>(ShadowPass::kCascadeCount), 0.92f, 1.35f, 0.0f);
        pfc.fogParams = XMFLOAT4(tuning.fogStart, tuning.fogEnd, tuning.fogDensity, 0.0f);
        pfc.windParams = XMFLOAT4(tuning.windStrength, tuning.windFreq, static_cast<float>(ctx.totalSeconds), 1.0f);
        pfc.screenParams =
            XMFLOAT4(static_cast<float>(m_width), static_cast<float>(m_height),
                     1.0f / static_cast<float>(m_width), 1.0f / static_cast<float>(m_height));

        // 风之杖式动态水：小帆船周围的泡沫环（半径取船体半长 × 船缩放 × 调参半径倍率，强度可调）
        pfc.waterFx = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
        const int boatMesh = m_props.FindMesh("boat");
        if (boatMesh >= 0 && !m_props.Instances(static_cast<uint32_t>(boatMesh)).empty()) {
            const PropInstance& boat = m_props.Instances(static_cast<uint32_t>(boatMesh)).front();
            pfc.waterFx = XMFLOAT4(boat.position.x, boat.position.z, 2.55f * boat.scale * tuning.boatRingRadius,
                                   tuning.boatRingGain);
        }
        // M6 水面调参：x 格网胞元倍率 / y 覆盖偏移 / z 涌浪增益 / w 白浪阈值偏移（正偏置 = 更多白浪 → 阈值降低）
        pfc.waterParams = XMFLOAT4(tuning.latticeCell, tuning.foamCoverage, tuning.swellGain, -0.20f * tuning.whitecapBias);
        pfc.waterParams2 = XMFLOAT4(tuning.shoreRingSpeed, 0.0f, 0.0f, 0.0f);

        // M5 后处理参数：Bloom 强度 / 曝光 / SSAO 强度 / SSAO 半径倍率（关闭时把强度置 0，链路照常跑以便 A/B 对比）
        pfc.postParams = XMFLOAT4(m_bloomEnabled ? tuning.bloom : 0.0f, tuning.exposure,
                                  m_ssaoEnabled ? tuning.ssao : 0.0f, tuning.ssaoRadius);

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
    m_postPass.RenderOutline(list, cbAddr, m_srvHeap, m_depthSrvIndex, m_outlineVisible ? tuning.outline : 0.0f);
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
    m_hudData.title = "STYLIZED ISLAND  /  M6 TUNING PANEL (P) + POST FX";
    m_hudData.showPanel = m_hudVisible;
    m_hudData.gradientBackground = false;
    m_hudData.screenW = m_width;
    m_hudData.screenH = m_height;
    m_hudData.scale = 2.0f;
    m_hudData.lines.clear();

    char buf[256];
    const uint32_t frameIndex = m_frameCounter % kFrameCount;

    m_hudData.lines.push_back({std::string("GPU  : ") + Narrow(m_device.AdapterName()), 0xFFBFF0FFu});

    std::snprintf(buf, sizeof(buf), "RES  : %ux%u  VSYNC %s  T %.1fS", m_width, m_height, m_vsync ? "ON" : "OFF",
                  totalSeconds);
    m_hudData.lines.push_back({buf, 0xFFBFF0FFu});

    std::snprintf(buf, sizeof(buf), "FPS  : %.1f   CPU %.2f MS", fps, cpuMs);
    m_hudData.lines.push_back({buf, 0xFFFFF2C4u});

    std::snprintf(buf, sizeof(buf), "GPU  : %.2f MS", m_profiler.TotalMs(frameIndex));
    m_hudData.lines.push_back({buf, 0xFFFFF2C4u});

    const uint32_t passCount = m_profiler.PassCount(frameIndex);
    for (uint32_t i = 0; i < passCount; ++i) {
        std::snprintf(buf, sizeof(buf), "  - %-7s %5.2f MS", m_profiler.PassName(frameIndex, i),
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
    const uint32_t hudTris = m_hud.VertexCount() / 3;
    // DrawCall：阴影(地形 3 + 植被投影 3×Ns + 道具 3×M) + 天空 1 + 地形 1 + 植被 N + 道具(接触 1 + 主体 M + 描边 K)
    //           + 水面 1 + 云团 1 + 后处理 postDc（描边 + TAA + SSAO 2 + Bloom 7 + 合成）+ HUD 1；草不投影，Ns 不含草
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
    const uint32_t dcCount = 3u + 3u * vegShadowKinds + 3u * propMeshes + 1u + 1u + vegKinds +
                             (m_props.ContactIndexCount() > 0 ? 1u : 0u) + propMeshes + propOutline + 1u + 1u + postDc + 1u;
    std::snprintf(buf, sizeof(buf), "TRI  : %u  (TERR %u VEG %u PROP %u)  DC : %u",
                  terrainTris + vegTris + propTris + propExtraTris + cloudTris + postTris + hudTris, terrainTris,
                  vegTris, propTris, dcCount);
    m_hudData.lines.push_back({buf, 0xFFBFF0FFu});

    std::snprintf(buf, sizeof(buf), "POST : TAA %s  SSAO %s  BLOOM %s  ACES  HDR16F", m_taaEnabled ? "ON" : "OFF",
                  m_ssaoEnabled ? "ON" : "OFF", m_bloomEnabled ? "ON" : "OFF");
    m_hudData.lines.push_back({buf, 0xFFFFF2C4u});

    std::snprintf(buf, sizeof(buf), "VEG  : TREE %u BUSH %u ROCK %u GRASS %u",
                  m_vegetation.InstanceCount(VegKind::Tree), m_vegetation.InstanceCount(VegKind::Bush),
                  m_vegetation.InstanceCount(VegKind::Rock), m_vegetation.InstanceCount(VegKind::Grass));
    m_hudData.lines.push_back({buf, 0xFF9AE6B4u});

    std::snprintf(buf, sizeof(buf), "PROP : %u INST  %u MESH  BOAT %u  OUTLINE %s", m_props.InstanceTotal(),
                  propMeshes, m_props.BoatCount(), m_outlineVisible ? "ON" : "OFF");
    m_hudData.lines.push_back({buf, 0xFF9AE6B4u});

    std::snprintf(buf, sizeof(buf), "CAM  : DIST %.0fM  YAW %.0f  PITCH %.0f", m_camera.Distance(),
                  m_camera.Yaw() * 57.29578f, m_camera.Pitch() * 57.29578f);
    m_hudData.lines.push_back({buf, 0xFFBFF0FFu});

    std::snprintf(buf, sizeof(buf), "SUN  : ELEV %.0f  AZIM %.0f  PALETTE %s", m_tuning.Params().sunElevation,
                  m_tuning.Params().sunAzimuth,
                  m_tuning.Params().palette == 0   ? "CLEAR"
                  : m_tuning.Params().palette == 1 ? "VIVID"
                  : m_tuning.Params().palette == 2 ? "PASTEL"
                  : m_tuning.Params().palette == 3 ? "GOLDEN"
                                                   : "TWILIGHT");
    m_hudData.lines.push_back({buf, 0xFFFFF2C4u});

    m_hudData.lines.push_back({"RMB LOOK / LMB DRAG / WHEEL / WASD PAN / QE UP", 0xFF8FA8C0u});
    m_hudData.lines.push_back({"ARROWS SUN / 1-2-3 MORN-NOON-DUSK / R RESET CAM", 0xFF8FA8C0u});
    m_hudData.lines.push_back({"P TUNE PANEL / F1 HUD / V VSYNC / O OUTLINE / B BLOOM", 0xFF8FA8C0u});
    m_hudData.lines.push_back({"N SSAO / T TAA / ESC QUIT", 0xFF8FA8C0u});

    // M6：右侧调参面板（仅面板打开且 HUD 可见时绘制）
    m_hudData.showRightPanel = m_hudVisible && m_tuning.Open();
    if (m_hudData.showRightPanel) {
        m_tuning.BuildPanel(m_hudData.rightTitle, m_hudData.rightLines);
    } else {
        m_hudData.rightTitle.clear();
        m_hudData.rightLines.clear();
    }
}

}  // namespace si
