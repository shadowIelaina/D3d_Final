#pragma once
// 后处理 Pass（M5）：
//   · HDR 场景目标（RGBA16F）—— SKY/TERRAIN/VEG/PROP/WATER/CLOUD 全部渲染到这里
//   · SSAO：半分辨率 R8，由主深度重建法线 + 12 采样半球 + 深度双边模糊
//   · Bloom：半分辨率亮部预过滤 → 1/4、1/8、1/16 降采样 → 逐级 3×3 tent 上采样累加
//   · 合成：scene × SSAO + Bloom → 线性化 → ACES → 显示空间（轻微对比/饱和补偿）→ 后台缓冲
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
    static constexpr uint32_t kTargetCount = 7;  // scene / ssaoRaw / ssaoBlur / bloom0..3
    static constexpr uint32_t kBloomLevels = 4;

    void Create(ID3D12Device* device, ShaderCompiler& compiler, DescriptorHeap& srvHeap, uint32_t width,
                uint32_t height, DXGI_FORMAT backBufferFormat);
    void Destroy();
    void Resize(uint32_t width, uint32_t height);

    // 场景 Pass 的输出目标（HDR，RGBA16F）
    D3D12_CPU_DESCRIPTOR_HANDLE SceneRtv() const { return m_scene.rtv; }
    uint32_t SceneSrvIndex() const { return m_srvBase + 0; }

    // 半分辨率 SSAO + 深度双边模糊（t0 = 主深度 SRV 索引，由调用方给出）
    void RenderSsao(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                    DescriptorHeap& srvHeap, uint32_t depthSrvIndex);

    // Bloom 金字塔：prefilter（scene → bloom0）→ 降采样 → 上采样累加（结果在 bloom0）
    // 进入时场景色仍是 RENDER_TARGET，本函数内部把它切到 PIXEL_SHADER_RESOURCE
    void RenderBloom(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                     DescriptorHeap& srvHeap);

    // 合成 + 色调映射 → 后台缓冲（t0 = scene, t1 = bloom0, t2 = ssaoBlur）
    void RenderComposite(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                         DescriptorHeap& srvHeap, D3D12_CPU_DESCRIPTOR_HANDLE backBufferRtv, uint32_t width,
                         uint32_t height);

    // 帧末把自持 RT 切回 RENDER_TARGET（供下一帧场景 / SSAO / Bloom 写入）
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

    uint32_t m_srvBase = 0;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
};

}  // namespace si
