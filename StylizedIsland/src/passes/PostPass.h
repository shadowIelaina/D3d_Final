#pragma once
// 后处理 Pass（M5 / M5b）：
//   · HDR 场景目标（RGBA16F）—— SKY/TERRAIN/VEG/PROP/WATER/CLOUD 全部渲染到这里
//   · 全屏深度/法线描边（M5b）：Roberts Cross → 深蓝墨线 alpha 混合到 HDR 场景（随后 TAA 抗锯齿）
//   · TAA（M5b）：Halton 抖动投影 + 历史重投影 + 3×3 邻域 AABB clamp → 历史缓冲乒乓（RGBA16F，a = 视深）
//   · SSAO：半分辨率 R8，由主深度重建法线 + 12 采样半球 + 深度双边模糊
//   · Bloom：半分辨率亮部预过滤（来自 TAA 结果）→ 1/4、1/8、1/16 降采样 → 逐级 3×3 tent 上采样累加
//   · 合成：resolved × SSAO + Bloom → 线性化 → ACES → 显示空间（轻微对比/饱和补偿）→ 后台缓冲
// 所有全屏 Pass 共用 1 个根签名：b0 每帧常量（根 CBV）、b1 每 Pass 参数（4 个根常量）、
// t0/t1/t2 三张单描述符表（每 Pass 可指向任意 SRV 槽）、s0 线性 Clamp、s1 点 Clamp。
#include "core/D3D12Common.h"
#include "core/DescriptorHeap.h"
#include "render/FrameConstants.h"

namespace si {

class ShaderCompiler;

// 场景 Pass 统一输出到 HDR 中间目标（显示参考色，允许 >1 供 Bloom/ACES 使用）
inline constexpr DXGI_FORMAT kSceneColorFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;

class PostPass {
public:
    static constexpr uint32_t kTargetCount = 9;  // scene / ssaoRaw / ssaoBlur / bloom0..3 / taa[0..1]
    static constexpr uint32_t kBloomLevels = 4;

    void Create(ID3D12Device* device, ShaderCompiler& compiler, DescriptorHeap& srvHeap, uint32_t width,
                uint32_t height, DXGI_FORMAT backBufferFormat);
    void Destroy();
    void Resize(uint32_t width, uint32_t height);

    // 场景 Pass 的输出目标（HDR，RGBA16F）
    D3D12_CPU_DESCRIPTOR_HANDLE SceneRtv() const { return m_scene.rtv; }
    uint32_t SceneSrvIndex() const { return m_srvBase + 0; }
    uint32_t ResolvedSrvIndex() const { return m_srvBase + 7 + m_taaRead; }   // TAA 后的最新结果

    // M5b 全屏描边：t0 = 主深度（R32_FLOAT），alpha 混合直接盖到 HDR 场景（场景保持 RENDER_TARGET）
    void RenderOutline(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                       DescriptorHeap& srvHeap, uint32_t depthSrvIndex, float strength);

    // M5b TAA：t0 = 场景 HDR，t1 = 上一帧历史，t2 = 主深度；输出写到另一张历史目标并翻转读索引。
    // resetHistory = true（首帧/尺寸变化/开关 TAA 后）时历史权重为 0，直接输出当前帧。
    void RenderTaa(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                   DescriptorHeap& srvHeap, uint32_t depthSrvIndex, bool resetHistory);

    // 半分辨率 SSAO + 深度双边模糊（t0 = 主深度 SRV 索引，由调用方给出）
    void RenderSsao(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                    DescriptorHeap& srvHeap, uint32_t depthSrvIndex);

    // Bloom 金字塔：prefilter（TAA 结果 → bloom0）→ 降采样 → 上采样累加（结果在 bloom0）
    void RenderBloom(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                     DescriptorHeap& srvHeap);

    // 合成 + 色调映射 → 后台缓冲（t0 = TAA 结果, t1 = bloom0, t2 = ssaoBlur）
    void RenderComposite(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                         DescriptorHeap& srvHeap, D3D12_CPU_DESCRIPTOR_HANDLE backBufferRtv, uint32_t width,
                         uint32_t height);

    // 帧末把自持 RT 切回 RENDER_TARGET（供下一帧场景 / 描边 / TAA / SSAO / Bloom 写入）
    void RestoreTargets(ID3D12GraphicsCommandList* list);

    bool Valid() const { return m_psoSsao != nullptr; }

private:
    struct Target {
        ComPtr<ID3D12Resource> res;
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_RENDER_TARGET;
        uint32_t width = 0;
        uint32_t height = 0;
    };

    void CreateTargets(uint32_t width, uint32_t height);
    void DestroyTargets();
    void Transition(ID3D12GraphicsCommandList* list, Target& t, D3D12_RESOURCE_STATES to);
    void Draw(ID3D12GraphicsCommandList* list, ID3D12PipelineState* pso, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
              const float post[4], DescriptorHeap& srvHeap, uint32_t srv0, uint32_t srv1, uint32_t srv2,
              D3D12_CPU_DESCRIPTOR_HANDLE rtv, uint32_t width, uint32_t height);

    ID3D12Device* m_device = nullptr;
    DescriptorHeap* m_srvHeap = nullptr;
    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_psoOutline;
    ComPtr<ID3D12PipelineState> m_psoTaa;
    ComPtr<ID3D12PipelineState> m_psoSsao;
    ComPtr<ID3D12PipelineState> m_psoSsaoBlur;
    ComPtr<ID3D12PipelineState> m_psoPrefilter;
    ComPtr<ID3D12PipelineState> m_psoDown;
    ComPtr<ID3D12PipelineState> m_psoUp;
    ComPtr<ID3D12PipelineState> m_psoTonemap;

    DescriptorHeap m_rtvHeap;
    Target m_scene;
    Target m_ssaoRaw;
    Target m_ssaoBlur;
    Target m_bloom[kBloomLevels];
    Target m_taa[2];
    uint32_t m_taaRead = 0;   // 当前可作为"最新结果"读取的那张（写入另一张后翻转）

    uint32_t m_srvBase = 0;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
};

}  // namespace si
