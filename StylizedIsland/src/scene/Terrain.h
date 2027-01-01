#pragma once
// 地形：程序化高度场（径向衰减 + 域扭曲 fBm + 流水刻沟 + 简化侵蚀）
//       → 生物群系 splat 权重烘焙 → 分块 LOD 网格（裙边隐藏接缝，合并为单 VB/IB）
// CPU 数据在 Generate() 里算一次并保留，设备丢失后只需 CreateGpu() 重建 GPU 资源。
#include <DirectXMath.h>

#include <vector>

#include "core/D3D12Common.h"

namespace si {

class DescriptorHeap;
class Uploader;

// 48 字节/顶点：位置 12 + 法线 12 + 世界 UV 8 + 顶点色 16
struct TerrainVertex {
    DirectX::XMFLOAT3 position;
    DirectX::XMFLOAT3 normal;
    DirectX::XMFLOAT2 uv;
    DirectX::XMFLOAT4 color;
};

class Terrain {
public:
    static constexpr float kWorldSize = 384.0f;      // 岛域边长（米）
    static constexpr uint32_t kHeightRes = 1024;     // 高度场分辨率
    static constexpr uint32_t kSplatRes = 1024;      // splat 贴图分辨率

    // 一次性 CPU 生成（高度场 / 侵蚀 / 关卡地形雕刻 / splat / 网格）
    //   trail：关卡主线折线（世界 XZ 米）。非空时沿折线雕刻一条自然山腰台地走廊——
    //     压平横坡（上坡侧削壁、下坡侧填肩，形成一眼可辨的「路」）+ 沿程高程平滑（局部凸包削掉、
    //     凹坑填平）+ splat 涂成踩实的土路（草/岩让位给土色，树也不再生在路上）。
    //     近水 / 桥段（原始高度 < ~1.1 m）不雕刻，断桥与浅滩保持原样。
    //   keepNarrow：隘口保护点（岩石门等）——3 m 内改用「窄槽」雕刻（只沿中心线压平 ~2 m 宽，两侧留天然陡壁，
    //     走廊仍 ≤2.6 m 供「击碎岩石」堵路，但上坡打石头的路本身平缓不卡脚），3→7.5 m 平滑过渡回宽台地。
    //   上坡削坡为封顶坡率（kBankSlope=0.44）+ 沿线坡度合成 ≤35° 可走，避免切出 45°+ 的「隐形墙」卡脚。
    void Generate(uint32_t seed, const std::vector<DirectX::XMFLOAT2>& trail = {},
                  const std::vector<DirectX::XMFLOAT2>& keepNarrow = {});

    void CreateGpu(ID3D12Device* device, DescriptorHeap& srvHeap, Uploader& uploader, uint32_t splatSrvIndex);
    void DestroyGpu();

    bool HasGpu() const { return m_vb != nullptr; }
    ID3D12Resource* VertexBuffer() const { return m_vb.Get(); }
    ID3D12Resource* IndexBuffer() const { return m_ib.Get(); }
    D3D12_VERTEX_BUFFER_VIEW VertexView() const;
    D3D12_INDEX_BUFFER_VIEW IndexView() const;

    uint32_t IndexCount() const { return m_indexCount; }
    uint32_t TriangleCount() const { return m_indexCount / 3; }
    uint32_t VertexCount() const { return m_vertexCount; }

    // 双线性采样高度（米）
    float HeightAt(float x, float z) const;

    // 双线性采样地表法线（用于植被/道具贴地与坡度筛选）
    DirectX::XMFLOAT3 NormalAt(float x, float z) const;

    // 双线性采样 splat 权重（已归一化：R=岩 G=沙 B=草 A=水下），供植被按地表类型散布
    DirectX::XMFLOAT4 SplatAt(float x, float z) const;

    // 双线性采样「踩实土路」权重（0..1；主线 2 m 内接近 1，向外衰减到 0；无主线时恒 0）——
    //   植被/装饰物据此避让路面，保证路中间没有杂物
    float TrailWeightAt(float x, float z) const;

private:
    void GenerateHeightfield(uint32_t seed);
    void ApplyErosion();
    void ApplyTrailShaping(const std::vector<DirectX::XMFLOAT2>& trail,
                           const std::vector<DirectX::XMFLOAT2>& keepNarrow, uint32_t seed);
    void BakeSplat(uint32_t seed);
    void BuildMesh();
    DirectX::XMFLOAT3 SampleNormal(float x, float z, float spacing) const;
    DirectX::XMFLOAT4 VertexColorAt(float x, float z, float height) const;

    std::vector<float> m_heights;      // kHeightRes²
    std::vector<float> m_trailMask;    // kHeightRes² 踩实土路权重（0..1，无主线时为空），BakeSplat 混土色
    std::vector<uint8_t> m_splat;      // kSplatRes² × RGBA8（已归一化权重）
    std::vector<TerrainVertex> m_vertices;
    std::vector<uint32_t> m_indices;

    ComPtr<ID3D12Resource> m_vb;
    ComPtr<ID3D12Resource> m_ib;
    ComPtr<ID3D12Resource> m_splatTex;
    uint32_t m_vertexCount = 0;
    uint32_t m_indexCount = 0;
    uint32_t m_splatSrvIndex = 0;
};

}  // namespace si
