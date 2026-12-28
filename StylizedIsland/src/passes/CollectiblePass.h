#pragma once
// 收集物外观（P1 V-16 前半）：把 B-09 的 8 个收集点画成地上的低模小物件。
//   · 8 种程序化造型/配色（海玻璃 / 贝壳 / 漂流木 / 铃铛 / 御守 / 小神像 / 旧铜钱 / 海图碎片），
//     顶点色 + Ramp 行 0 Cel 色阶，沿用 Prop.hlsl 的 StylizedShade 与 inverted-hull 墨线描边；
//     不读外部模型文件、不引第三方依赖。
//   · 物件略悬浮（地面上方 0.55 m + 正弦浮动）并缓慢自转，方便被发现。
//   · 被拾取那一刻 0.22 s 缩没（同时微微上浮），随后不再提交绘制；拾取瞬间交给 Renderer 播一簇短促碎屑。
//   · 网格静态（Create 时一次上传），实例数据每帧写进本帧 UploadArena（8 × 48 B），无每帧 GPU 阻塞上传。
#include <DirectXMath.h>

#include <cstdint>
#include <vector>

#include "core/D3D12Common.h"
#include "scene/Props.h"   // PropVertex / PropInstance（与道具共用顶点/实例布局）

namespace si {

class ShaderCompiler;
class Uploader;
class Terrain;
class WorldRuntime;
class DescriptorHeap;
struct UploadArena;

class CollectiblePass {
public:
    static constexpr uint32_t kMaxCollectibles = 8;      // 与 --verify-route 的「每岛恰好 8 个」一致
    static constexpr float kHoverHeight = 0.95f;         // 悬浮基准高度（米，相对地面；草叶 0.45~0.60 m + 缓坡起伏，抬高才不会"看着像没有"）
    static constexpr float kShrinkSeconds = 0.22f;       // 拾取缩没时长（秒）

    void Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat, Uploader& uploader);
    void Destroy();
    bool Valid() const { return m_pso != nullptr; }

    // 换岛 / 重建：清空拾取与动画状态（网格 CPU 数据保留）
    void Reset();

    // 每帧：读世界拾取状态，推进悬浮 / 自转 / 拾取缩没；新拾取的点记入 PendingBursts
    void Update(float deltaSeconds, float timeSeconds, const WorldRuntime& world, const Terrain& terrain);

    // 拾取瞬间的位置（Renderer 取走后复用碎石粒子池播一小簇金色闪屑）
    struct Burst {
        float x = 0.0f, y = 0.0f, z = 0.0f;
    };
    const std::vector<Burst>& PendingBursts() const { return m_pendingBursts; }
    void ClearPendingBursts() { m_pendingBursts.clear(); }

    // 主通道 + 描边：写主深度（随后全屏描边也会读到它们），接在 PropPass 之后
    void Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                D3D12_CPU_DESCRIPTOR_HANDLE rtv, D3D12_CPU_DESCRIPTOR_HANDLE dsv, UploadArena& arena,
                DescriptorHeap& srvHeap, uint32_t srvTableBase, uint32_t width, uint32_t height,
                bool drawOutline);

    // HUD 统计：本帧真正提交的物件数 / 三角 / DrawCall
    uint32_t VisibleCount() const;
    uint32_t TriangleCount() const;
    uint32_t DrawCallCount(bool outline) const;

private:
    struct Shape {
        uint32_t indexOffset = 0;
        uint32_t indexCount = 0;
    };
    struct Item {
        bool bound = false;     // 世界里有这个收集点
        bool collected = false; // 已被拾取（开始缩没）
        bool hidden = false;    // 缩没完成，不再绘制
        float shrink = 0.0f;    // 拾取后经过的秒数
        float phase = 0.0f;     // 浮动 / 自转相位（每件错开）
        float baseScale = 1.6f;
        float x = 0.0f, y = 0.0f, z = 0.0f;
        PropInstance inst{};
    };

    void BuildMeshes();
    void BuildShape(uint32_t index);

    std::vector<Shape> m_shapes;
    std::vector<Item> m_items;
    std::vector<Burst> m_pendingBursts;
    std::vector<PropVertex> m_meshVerts;      // 8 件合并成一份静态 VB（Create 时上传）
    std::vector<uint32_t> m_meshIndices;      // 每件的索引区间见 m_shapes
    uint32_t m_triangles = 0;

    ComPtr<ID3D12Resource> m_meshVb;
    ComPtr<ID3D12Resource> m_meshIb;
    D3D12_VERTEX_BUFFER_VIEW m_meshVbView{};
    D3D12_INDEX_BUFFER_VIEW m_meshIbView{};

    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_pso;
    ComPtr<ID3D12PipelineState> m_outlinePso;
};

}  // namespace si
