#pragma once
// 碎石粒子 Pass（P1 V-08 收尾）：击碎岩石那一刻在原位置播放「碎石块飞散 + 少量尘土」。
//   · CPU 侧固定容量粒子池（碎石块 + 尘土团），每帧积分重力 / 地面反弹 / 寿命；
//     播完即从池里移除，GPU 缓冲每帧从上传竞技场重建，无粒子时不提交任何 Draw → 不留残留实例。
//   · 视觉与现有 Q 版低模一致：碎石块是低模棱锥块（平面法线 + 顶点色），走 StylizedShade
//     （Ramp 行 0 Cel 色阶 + CSM 阴影 + 距离雾）；尘土是相机朝向软圆 billboard（alpha 混合、不写深度），
//     颜色取 Ramp 行 4（岩石渐变）浅色端。无贴图、无第三方依赖。
//   · 参数（数量 / 初速 / 寿命 / 重力）集中在 Params 常量，IslandDesc 之外的 [fx.debris] ini 可覆盖。
#include <DirectXMath.h>

#include <cstdint>
#include <vector>

#include "core/D3D12Common.h"

namespace si {

class ShaderCompiler;
class Terrain;
struct UploadArena;

class DebrisPass {
public:
    // 硬上限：粒子池与每帧上传量的上界（ini 值会被钳到这两个范围内）
    static constexpr uint32_t kMaxChunks = 128;
    static constexpr uint32_t kMaxDust = 32;

    // 可调参数：代码缺省值即实机验收值；岛 ini 的 [fx.debris] 同名字段可覆盖
    struct Params {
        uint32_t chunkCount = 44;    // 每次击碎喷出的碎石块数量
        uint32_t dustCount = 9;      // 每次击碎的尘土团数量
        float speed = 3.4f;          // 碎石初速（米/秒，向半球外随机方向）
        float speedJitter = 0.55f;   // 初速随机抖动（±比例）
        float life = 0.90f;          // 碎石寿命（秒）
        float lifeJitter = 0.30f;    // 寿命随机抖动（±比例）
        float gravity = 9.4f;        // 重力（米/秒²；略低于 9.8，卡通滞空感）
        float sizeMin = 0.07f;       // 碎石半尺寸下限（米）
        float sizeMax = 0.17f;       // 碎石半尺寸上限（米）
        float dustLife = 1.20f;      // 尘土寿命（秒）
        float dustRise = 0.55f;      // 尘土上升速度（米/秒）
        float dustSize = 1.05f;      // 尘土团最大直径（米）
    };

    void Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat);
    void Destroy();
    bool Valid() const { return m_chunkPso != nullptr; }

    // ini 覆盖后调用（创建前/后均可；会清空在飞粒子，避免参数只对新粒子半生效）
    void Configure(const Params& params);
    const Params& GetParams() const { return m_params; }

    // 击碎瞬间：在原点 (x, y, z) 炸开一簇碎石 + 尘土
    void SpawnBurst(float x, float y, float z);

    // P1 V-16：收集物拾取——复用同一粒子池放一小簇短促的金色闪屑（HDR 暖金、0.3~0.5 s 缩没）
    void SpawnPickupBurst(float x, float y, float z);

    // 每帧推进：重力 / 地面反弹 / 缩小淡出 / 过期回收（terrain 提供地面高度）
    void Update(float deltaSeconds, const Terrain& terrain);

    // 每帧把活着的粒子展开成世界空间三角形写进本帧上传竞技场（无粒子时返回 0 顶点）
    void BuildVertices(const DirectX::XMFLOAT3& cameraPos, UploadArena& arena,
                       D3D12_VERTEX_BUFFER_VIEW& chunkVb, uint32_t& chunkVertices,
                       D3D12_VERTEX_BUFFER_VIEW& dustVb, uint32_t& dustVertices) const;

    // 画到 HDR 场景缓冲 + 主深度（碎石写深度/受描边，尘土 alpha 混合不写深度）
    void Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                D3D12_CPU_DESCRIPTOR_HANDLE rtv, D3D12_CPU_DESCRIPTOR_HANDLE dsv,
                const D3D12_VERTEX_BUFFER_VIEW& chunkVb, uint32_t chunkVertices,
                const D3D12_VERTEX_BUFFER_VIEW& dustVb, uint32_t dustVertices, class DescriptorHeap& srvHeap,
                uint32_t srvTableBase, uint32_t width, uint32_t height);

    uint32_t AliveChunks() const { return static_cast<uint32_t>(m_chunks.size()); }
    uint32_t AliveDust() const { return static_cast<uint32_t>(m_dust.size()); }
    void Clear();

private:
    // 单块碎石：位置 / 速度 / 半尺寸 / 非均匀形状 / 自转 / 寿命
    struct Chunk {
        DirectX::XMFLOAT3 pos{};
        DirectX::XMFLOAT3 vel{};
        DirectX::XMFLOAT3 shape{1.0f, 1.0f, 1.0f};
        DirectX::XMFLOAT3 axis{0.0f, 1.0f, 0.0f};
        float size = 0.1f;
        float rot = 0.0f;
        float spin = 0.0f;
        float age = 0.0f;
        float life = 1.0f;
        float tone = 1.0f;
        DirectX::XMFLOAT3 albedo{0.52f, 0.50f, 0.47f};   // 基色：碎石默认 = rock_block 顶点色；拾取闪屑 = 暖金
    };
    // 单团尘土：位置 / 速度 / 目标直径 / 寿命
    struct Dust {
        DirectX::XMFLOAT3 pos{};
        DirectX::XMFLOAT3 vel{};
        float size = 0.5f;
        float age = 0.0f;
        float life = 1.0f;
        float seed = 0.0f;
        float tone = 1.0f;
    };

    float NextFloat();   // [0,1) xorshift32，纯 CPU，不引 <random>
    void PushChunk(const Chunk& c);
    void PushDust(const Dust& d);

    Params m_params{};
    uint32_t m_rng = 0x9E3779B9u;
    std::vector<Chunk> m_chunks;
    std::vector<Dust> m_dust;

    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_chunkPso;
    ComPtr<ID3D12PipelineState> m_dustPso;
};

}  // namespace si
