#pragma once
// 道具与地标（M4）：读 assets/props.siprop（tools/bake_props.py 离线烘焙的低模道具），
// 按地形规则摆放实例，GPU 侧每件道具一份静态网格 VB/IB + 一份实例缓冲，DrawIndexedInstanced 绘制。
//   · 含 鸟居 / 石灯 / 水井 / 长椅 / 小祠 / 地藏 / 樱花 / 木拱桥 / 栅栏 / 石墙 / 芦苇 / 竹丛 / 小帆船 等
//   · 接触阴影：每个落地实例在 CPU 侧生成一小块贴合地形的 3×3 网格（ContactVertex），PropPass 半透明画
//   · 描边：实例的 outline 字段给出宽度系数，PropPass 用 inverted-hull 画细墨线
#include <DirectXMath.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/D3D12Common.h"

namespace si {

class Uploader;
class Terrain;
class Vegetation;
class WorldRuntime;
class SlimeSystem;

// 48 字节/顶点：位置 12 + 法线 12 + 顶点色 16 + extra 8
//   color.rgb = 显示色 albedo（材质基色 × 顶点 AO），color.a = Ramp LUT 行号（0 = Cel）
//   extra.x = roughness，extra.y = 自发光强度（0..1）
struct PropVertex {
    DirectX::XMFLOAT3 position;
    DirectX::XMFLOAT3 normal;
    DirectX::XMFLOAT4 color;
    DirectX::XMFLOAT2 extra;
};
static_assert(sizeof(PropVertex) == 48, "PropVertex 布局需与 bake_props.py / Prop.hlsl 一致");

// 48 字节/实例（输入槽 1，PER_INSTANCE_DATA）
struct PropInstance {
    DirectX::XMFLOAT3 position;  // 0   落点（世界坐标）
    float yaw;                   // 12  绕 Y 轴旋转（弧度）
    float scale;                 // 16  整体缩放
    float bob;                   // 20  >0：随波起伏（船）；幅度系数
    float sway;                  // 24  >0：风摆（樱花/竹/芦苇）；梢部最大摆幅（米）
    float tint;                  // 28  明度抖动 0..1
    float outline;               // 32  描边宽度系数（0 = 不描边）
    float pad0;                  // 36
    float pad1;                  // 40
    float pad2;                  // 44
};
static_assert(sizeof(PropInstance) == 48, "PropInstance 布局需与 PropPass 输入布局一致");

// 接触阴影斑顶点（28B）：世界坐标 + [-1,1] 局部 UV + 强度 + 填充
struct ContactVertex {
    DirectX::XMFLOAT3 position;
    DirectX::XMFLOAT2 uv;
    float strength;
    float pad;
};
static_assert(sizeof(ContactVertex) == 28, "ContactVertex 布局需与 Prop.hlsl 输入布局一致（偏移 0/12/20）");

struct PropDrawData {
    D3D12_VERTEX_BUFFER_VIEW meshVb{};
    D3D12_INDEX_BUFFER_VIEW meshIb{};
    D3D12_VERTEX_BUFFER_VIEW instanceVb{};
    uint32_t indexCount = 0;
    uint32_t instanceCount = 0;
};

struct PropMeshInfo {
    std::string name;
    uint32_t triangleCount = 0;
    uint32_t instanceCount = 0;
    bool outlineUsed = false;  // 是否有实例开启描边（描边通道据此跳过整件网格）
    // P1.5：该网格走「主角逐帧动画」入口（主通道 / 描边 / 阴影各用一套 Hero PSO）
    bool heroAnim = false;
    DirectX::XMFLOAT3 bboxMin{};
    DirectX::XMFLOAT3 bboxMax{};
};

class Props {
public:
    // 读取 assets/props.siprop（失败返回 false，渲染器跳过道具）
    bool Load(const std::wstring& path);

    // 一次性摆放：按地形高度/法线/splat 与植被位置避让，生成实例与接触阴影网格
    // excludeBoat=true 时跳过小帆船（B-03：船改由路线 A 的驾船系统动态摆放）
    void Place(const Terrain& terrain, const Vegetation& vegetation, uint32_t seed, bool excludeBoat = false);

    void CreateGpu(ID3D12Device* device, Uploader& uploader);
    void DestroyGpu();
    bool HasGpu() const { return m_gpuReady; }
    bool Loaded() const { return !m_meshes.empty(); }

    uint32_t MeshCount() const { return static_cast<uint32_t>(m_meshes.size()); }
    const PropMeshInfo& Mesh(uint32_t i) const { return m_meshes[i].info; }
    const PropDrawData& Draw(uint32_t i) const { return m_meshes[i].draw; }
    const std::vector<PropInstance>& Instances(uint32_t i) const { return m_meshes[i].instances; }
    int FindMesh(const char* name) const;

    uint32_t InstanceTotal() const;
    uint32_t ActiveMeshCount() const;   // 有实例的道具网格数（主通道 DC 数）
    uint32_t OutlineMeshCount() const;  // 开描边的道具网格数（描边通道 DC 数）
    uint32_t TriangleCount() const { return m_triangleCount; }        // 主通道三角
    uint32_t OutlineTriangleCount() const { return m_outlineTris; }   // 描边额外三角
    uint32_t ContactTriangleCount() const { return m_contactIndexCount / 3; }
    uint32_t BoatCount() const { return m_boatCount; }

    // B-03：网格索引查询（供路线 A 的驾船/主角系统定位网格）
    int BoatMeshIndex() const { return const_cast<Props*>(this)->FindMesh("boat"); }
    int HeroMeshIndex() const { return const_cast<Props*>(this)->FindMesh("hero"); }

    // A-05 收尾：把 boat 实例的位姿更新为实时 BoatPose（CPU 侧 + 重建 instance VB）
    // 找到 boat 网格与第一个 boat 实例，把 position/yaw/bob 覆写；返回 false 表示没有 boat。
    bool UpdateBoatInstance(float x, float y, float z, float yaw, float bob, Uploader& uploader);

    // A-07：程序化 Q 版主角（hero）——低模 ≤600 三角、顶点色 + Cel 行号 0、墨线描边，
    // 满足 WORKSTREAMS §2.4 B-03 的 hero 网格要求（B-03 落 bake_props.py 后由离线烘焙替换）。
    // 在 Load() 末尾调用，作为一件运行时网格追加（不进 props.siprop）。
    bool AppendHeroMesh();

    // P1.5 H-04：读 assets/hero.sihero（tools/bake_hero.py 离线烘焙的 KayKit Knight），
    //   用它的顶点色/索引/包围盒替换 hero 网格，并把逐帧位置/法线/平滑法线留成动画缓冲；
    //   失败/缺文件时保留 AppendHeroMesh() 的程序化兜底并打 WARN（实例 anim=0，走静态路径）。
    bool LoadHero(const std::wstring& path);
    bool HeroAnimLoaded() const { return !m_heroAnim.empty(); }
    uint32_t HeroAnimVertexCount() const { return m_heroVertexCount; }
    uint32_t HeroAnimFrameCount() const { return m_heroFrameCount; }
    D3D12_GPU_VIRTUAL_ADDRESS HeroAnimGpuAddress() const {
        return m_heroAnimGpu ? m_heroAnimGpu->GetGPUVirtualAddress() : 0;
    }
    // P1.5 H-05：本帧姿态（Renderer 每帧写；PropPass::RenderShadow 读它喂 b1 根常量）
    void SetHeroAnim(const DirectX::XMFLOAT4& a0, const DirectX::XMFLOAT4& a1) {
        m_heroAnim0 = a0;
        m_heroAnim1 = a1;
    }
    const DirectX::XMFLOAT4& HeroAnim0() const { return m_heroAnim0; }
    const DirectX::XMFLOAT4& HeroAnim1() const { return m_heroAnim1; }

    // P1 V-08：交互物实体化（早于 CreateGpu 调用；须在 Place 之后）——
    //   石灯复用 stone_lantern 网格 + 发光块（点燃后显形）；岩石 rock_block / 石块 stone_block 用程序化低模。
    //   运行时状态变化由 SyncInteractables 同步到实例（已碎隐藏 / 已亮发光 / 石块推走）。
    void SetupInteractables(const WorldRuntime& world, const Terrain& terrain);
    bool SyncInteractables(const WorldRuntime& world, const Terrain& terrain, Uploader& uploader);

    // 批次2：跳跃平台实体化（早于 CreateGpu 调用；须在 Place 之后、BuildIslandCpu 之后）——
    //   按 desc.jumpPads 摆 bridge_deck（断桥桥面）/ jump_step（跳台石台）实例，落点高度对齐 topY。
    void SetupJumpPads(const WorldRuntime& world, const Terrain& terrain);
    // 批次8：推块机关门——按 desc.barriers 摆「参道石门」（横挡主线，宽 = |b-a|）；并在解锁推块槽位处摆
    //   「机关凹槽」push_socket（把石块推到这里的视觉靶位）。SyncBarriers 每帧按解锁状态让石门沉入地下。
    void SetupBarriers(const WorldRuntime& world, const Terrain& terrain);
    bool SyncBarriers(const WorldRuntime& world, float dt, const Terrain& terrain, Uploader& uploader);

    // 批次32：支线蓝色史莱姆 + 灵珠掉落物实体化（CreateGpu 之前，按 [slime.NN] 顺序追加隐藏占位实例）
    void SetupSlimes(const WorldRuntime& world, const Terrain& terrain);
    // 每帧按 SlimeSystem 状态同步史莱姆（跳跃/受击鼓胀/死亡缩没）与灵珠（漂浮/自转/隐藏）
    bool SyncSlimes(const SlimeSystem& slimes, const Terrain& terrain, Uploader& uploader);

    // 批次33：集齐四颗灵珠解锁的外观奖励——灵珠神装配色（主角顶点色金白化 + 轻微自发光）与头顶灵珠光环
    void SetupHeroAura();
    bool UpdateHeroAura(float x, float y, float z, float yaw, float scale, Uploader& uploader);
    bool SetHeroRewardAppearance(bool on, Uploader& uploader);

    // 批次2：参道灯笼线（[guide] 折线驱动）——小号石灯笼 + 常亮发光罩（与唯一可交互大石灯区分），
    //   距任一跳跃平台 12 m 内自动加密（间距变密 = 跳跃提示）；避让交互物/收集物/平台。
    void SetupGuideLanterns(const WorldRuntime& world, const Terrain& terrain);

    // 批次2：神导光柱——跟随流程目标点（x, z 贴地）+ 阶段变色（重写顶点色并上传网格 VB）；
    //   hide=true 时缩放归零隐藏（未加载岛 / Epilogue）。位置/颜色与上次相同时不重复上传。
    bool UpdateBeacon(float x, float z, const DirectX::XMFLOAT4& color, bool hide, Uploader& uploader,
                      const Terrain& terrain);

    // P1 V-08 收尾：击碎岩石事件——SyncInteractables 检测到 Break 转 Done 时记下岩体中心，
    // Renderer 每帧取走并在原位置播碎石粒子（岩石实例本身仍按原逻辑 scale=0 隐藏，互不影响）
    struct BreakBurst {
        float x = 0.0f, y = 0.0f, z = 0.0f;
    };
    const std::vector<BreakBurst>& PendingBreaks() const { return m_pendingBreaks; }
    void ClearPendingBreaks() { m_pendingBreaks.clear(); }

    // A-07：hero 动态实例驱动（PlayerPose）——scale ≤ 0 表示隐藏（驾船/上船过渡时）
    bool UpdateHeroInstance(float x, float y, float z, float yaw, float scale, Uploader& uploader);

    const D3D12_VERTEX_BUFFER_VIEW& ContactVb() const { return m_contactVbView; }
    const D3D12_INDEX_BUFFER_VIEW& ContactIb() const { return m_contactIbView; }
    uint32_t ContactIndexCount() const { return m_contactIndexCount; }

    // P4 V-31：主角脚下跟随柔边暗斑——每帧按 PlayerPose 重写 3×3 顶点并上传（strength=0 即隐藏）
    bool UpdateHeroContact(const Terrain& terrain, float x, float z, float radius, float strength,
                           Uploader& uploader);
    const D3D12_VERTEX_BUFFER_VIEW& HeroContactVb() const { return m_heroContactVbView; }
    const D3D12_INDEX_BUFFER_VIEW& HeroContactIb() const { return m_heroContactIbView; }
    uint32_t HeroContactIndexCount() const { return m_heroContactIndexCount; }

private:
    struct MeshData {
        PropMeshInfo info;
        std::vector<PropVertex> verts;
        std::vector<uint32_t> indices;
        std::vector<PropInstance> instances;
        ComPtr<ID3D12Resource> vb;
        ComPtr<ID3D12Resource> ib;
        ComPtr<ID3D12Resource> instVb;
        PropDrawData draw;
    };

    void AddInstance(uint32_t meshIndex, const PropInstance& inst);
    // 追加一块接触暗斑，返回其起始顶点索引（V-31 起交互物要按状态重写/熄灭）
    uint32_t BuildContactMesh(const Terrain& terrain, float x, float z, float radius, float strength);
    // 把一块 3×3 接触暗斑写进 out[0..8]（贴合地形 + 径向软边由 PSContact 处理）
    static void FillContactBlob(ContactVertex* out, const Terrain& terrain, float x, float z, float radius,
                                float strength);
    // 把 m_contactVerts[baseVertex..baseVertex+n) 的改动上传到静态接触缓冲
    void UploadContacts(Uploader& uploader, uint32_t baseVertex, uint32_t vertexCount);
    void CreateBuffer(ID3D12Device* device, Uploader& uploader, const void* data, uint64_t bytes,
                      D3D12_RESOURCE_STATES finalState, ComPtr<ID3D12Resource>& out);
    bool AppendInteractableMeshes();   // P1 V-08：程序化 rock_block / stone_block / lantern_glow 网格
    bool AppendJumpMeshes();           // 批次2：程序化 jump_step / bridge_deck / beacon_beam 网格
    bool UploadInstances(uint32_t meshIndex, Uploader& uploader);   // 同步单个网格实例缓冲

    // 批次2：神导光柱绑定（beacon_beam 网格 + 动态实例；AppendJumpMeshes 里创建，Load 末尾就位）
    int m_beaconMesh = -1;
    uint32_t m_beaconInst = 0;
    // 批次32：史莱姆 / 灵珠网格下标（动态实例，SyncSlimes 每帧覆写）
    int m_slimeMesh = -1;
    int m_slimePearlMesh = -1;
    // 批次33：灵珠光环网格 + 主角原始顶点色（外观奖励可逆重着色用）
    int m_heroAuraMesh = -1;
    bool m_heroOutfitOn = false;
    std::vector<DirectX::XMFLOAT4> m_heroBaseColors;
    std::vector<DirectX::XMFLOAT2> m_heroBaseExtras;
    DirectX::XMFLOAT4 m_beaconColor{};   // 上次写入的顶点色（相同则不重传）
    bool m_beaconColorValid = false;

    // P1 V-08：交互物 → 道具实例绑定（body = 主体网格/实例；glow = 石灯发光块）
    struct InteractBinding {
        uint16_t sysIndex = 0;
        uint8_t kind = 0;          // InteractKind
        int bodyMesh = -1;
        uint32_t bodyInst = 0;
        int glowMesh = -1;
        uint32_t glowInst = 0;
        int sealMesh = -1;         // 批次7：物理阻门的封印光栅（Locked 显形 / 解锁收起）；-1 = 无
        uint32_t sealInst = 0;
        float sealScale = 1.0f;    // 封印环缩放（岩石 1.25 罩住岩体；推块 0.70 贴合 1.9 m 石梁）
        float bodyScale = 1.0f;    // 灯体实例缩放（发光罩同缩放；save_lantern=1.0 / stone_lantern=1.45）
        int lastState = -1;        // -1 = 尚未同步
        float lastPushX = 0.0f;    // B-10：石块实例上次落点（多档推进时 Available 状态也会移动）
        float lastPushZ = 0.0f;
        // P4 V-31：该交互物的接触暗斑（岩石击碎后熄灭、石块推走后跟着搬家）；-1 = 无
        int contactBaseVertex = -1;
        float contactRadius = 0.0f;
        float contactStrength = 0.0f;
        float contactApplied = 0.0f;   // 暗斑当前实际强度（击碎=0 / 复原=contactStrength，避免重复上传）
        float contactAnchorX = 0.0f;   // 暗斑中心（岩石不动，重开复原时按它重铺）
        float contactAnchorZ = 0.0f;
    };
    std::vector<InteractBinding> m_interactBindings;
    std::vector<BreakBurst> m_pendingBreaks;   // P1 V-08 收尾：待播粒子的击碎事件（Renderer 取走即清）

    // 批次8：推块机关门绑定（mesh = gate_barrier；openT 0=闭 1=完全沉入地下）
    struct BarrierBinding {
        uint16_t descIndex = 0;
        int mesh = -1;
        uint32_t inst = 0;
        float baseY = 0.0f;
        float sinkDepth = 0.0f;
        float openT = 0.0f;
        float lastApplied = -1.0f;
    };
    std::vector<BarrierBinding> m_barrierBindings;

    std::vector<MeshData> m_meshes;
    std::vector<ContactVertex> m_contactVerts;

    // P1.5：主角逐帧动画（szhero 的 pos/nrm/snrm 三段连续拷成一块 float3 数组）
    std::vector<float> m_heroAnim;             // CPU 侧（CreateGpu 上传后仍保留，供设备丢失重建）
    ComPtr<ID3D12Resource> m_heroAnimGpu;      // NON_PIXEL_SHADER_RESOURCE，走根 SRV（t3）
    uint32_t m_heroVertexCount = 0;
    uint32_t m_heroFrameCount = 0;
    DirectX::XMFLOAT4 m_heroAnim0{};           // 本帧姿态（H-05 阴影 pass 读）
    DirectX::XMFLOAT4 m_heroAnim1{};
    std::vector<uint32_t> m_contactIndices;
    ComPtr<ID3D12Resource> m_contactVb;
    ComPtr<ID3D12Resource> m_contactIb;
    D3D12_VERTEX_BUFFER_VIEW m_contactVbView{};
    D3D12_INDEX_BUFFER_VIEW m_contactIbView{};
    uint32_t m_contactIndexCount = 0;
    uint32_t m_contactCount = 0;

    // P4 V-31：主角脚下暗斑（独立的 3×3 网格 + 固定索引，顶点每帧重写）
    std::vector<ContactVertex> m_heroContactVerts;
    ComPtr<ID3D12Resource> m_heroContactVb;
    ComPtr<ID3D12Resource> m_heroContactIb;
    D3D12_VERTEX_BUFFER_VIEW m_heroContactVbView{};
    D3D12_INDEX_BUFFER_VIEW m_heroContactIbView{};
    uint32_t m_heroContactIndexCount = 0;
    uint32_t m_triangleCount = 0;
    uint32_t m_outlineTris = 0;
    uint32_t m_boatCount = 0;
    bool m_gpuReady = false;
};

}  // namespace si
