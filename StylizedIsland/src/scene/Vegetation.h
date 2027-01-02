#pragma once
// 植被与自然点缀（M3）：程序化低模网格（阔叶树 / 灌木 / 草簇 / 岩石）+ 按地形规则散布实例。
//   · CPU 侧 Generate() 只做一次（网格生成 + 散布），设备丢失后 CreateGpu() 复用 CPU 数据重建 GPU 缓冲
//   · 每类资产一份静态网格 VB/IB（小） + 一份实例缓冲（大），绘制走 DrawIndexedInstanced
//   · 风场、双面草光照、Cel 光照在 shaders/Vegetation.hlsl 里完成；阴影在 ShadowPass 的级联里顺带绘制
#include <DirectXMath.h>

#include <cstdint>
#include <vector>

#include "core/D3D12Common.h"

namespace si {

class Uploader;
class Terrain;

// 48 字节/顶点：位置 12 + 法线 12 + 顶点色 16 + uv 8
//   color.rgb = 明度/染色系数（1.0 附近），color.a = Ramp LUT 行号（2 草 / 4 岩石 / 6 树冠 / 7 树皮）
//   uv.x = 植株内归一化高度（0 根 → 1 梢），风场按它算弯曲权重
//   uv.y = Ramp 渐变参数（根部暗 → 梢部亮）
struct VegVertex {
    DirectX::XMFLOAT3 position;
    DirectX::XMFLOAT3 normal;
    DirectX::XMFLOAT4 color;
    DirectX::XMFLOAT2 uv;
};
static_assert(sizeof(VegVertex) == 48, "VegVertex 布局需与 Vegetation.hlsl 输入布局一致");

// 48 字节/实例（渲染时绑到输入槽 1，PER_INSTANCE_DATA）
struct VegetationInstance {
    DirectX::XMFLOAT3 position;  // 0
    float yaw;                   // 12 绕 Y 轴旋转（弧度）
    float scale;                 // 16 整体缩放
    float swayPhase;             // 20 风场相位
    float tint;                  // 24 色相抖动 0..1
    float kind;                  // 28 0 树 / 1 灌木 / 2 草 / 3 岩（供片元判断草的双面/透光）
    DirectX::XMFLOAT4 wind;      // 32  x = 梢部摆幅（米，scale=1 时）
};
static_assert(sizeof(VegetationInstance) == 48, "VegetationInstance 布局需与输入布局一致");

enum class VegKind : uint32_t { Tree = 0, Bush = 1, Grass = 2, Rock = 3, Count = 4 };

// 某类资产可直接用于绘制的缓冲视图
struct VegDrawData {
    D3D12_VERTEX_BUFFER_VIEW meshVb{};
    D3D12_INDEX_BUFFER_VIEW meshIb{};
    D3D12_VERTEX_BUFFER_VIEW instanceVb{};
    uint32_t indexCount = 0;
    uint32_t instanceCount = 0;
};

class Vegetation {
public:
    static constexpr uint32_t kKindCount = static_cast<uint32_t>(VegKind::Count);

    // 一次性 CPU 生成：网格 + 散布（依赖地形高度/法线/splat 权重）
    //   clearings：需保持通透的点（存档石灯等），半径 6 m 内不长树、3 m 内无灌木/岩石、2 m 内无草簇，
    //   避免存档点被树冠/灌木挡住看不见
    void Generate(const Terrain& terrain, uint32_t seed,
                  const std::vector<DirectX::XMFLOAT2>& clearings = {});

    // GPU 资源（设备丢失后可单独重建，CPU 数据保留）
    void CreateGpu(ID3D12Device* device, Uploader& uploader);
    void DestroyGpu();
    bool HasGpu() const { return m_gpuReady; }

    const VegDrawData& Draw(VegKind kind) const { return m_draws[static_cast<uint32_t>(kind)]; }
    uint32_t InstanceCount(VegKind kind) const {
        return static_cast<uint32_t>(m_instances[static_cast<uint32_t>(kind)].size());
    }
    // 实例列表（M4 道具摆放用来避让树/灌木/岩石）
    const std::vector<VegetationInstance>& Instances(VegKind kind) const {
        return m_instances[static_cast<uint32_t>(kind)];
    }
    uint32_t TriangleCount() const { return m_triangleCount; }

private:
    void BuildTreeMesh();
    void BuildBushMesh();
    void BuildGrassMesh();
    void BuildRockMesh();
    void Scatter(const Terrain& terrain, uint32_t seed, const std::vector<DirectX::XMFLOAT2>& clearings);
    void CreateBuffer(ID3D12Device* device, Uploader& uploader, const void* data, uint64_t bytes,
                      D3D12_RESOURCE_STATES finalState, ComPtr<ID3D12Resource>& out);

    std::vector<VegVertex> m_meshVerts[kKindCount];
    std::vector<uint32_t> m_meshIndices[kKindCount];
    std::vector<VegetationInstance> m_instances[kKindCount];

    ComPtr<ID3D12Resource> m_meshVb[kKindCount];
    ComPtr<ID3D12Resource> m_meshIb[kKindCount];
    ComPtr<ID3D12Resource> m_instanceVb[kKindCount];
    VegDrawData m_draws[kKindCount];
    uint32_t m_triangleCount = 0;
    bool m_gpuReady = false;
};

}  // namespace si
