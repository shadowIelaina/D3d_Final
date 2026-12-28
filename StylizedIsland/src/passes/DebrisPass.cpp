#include "passes/DebrisPass.h"

#include <cmath>

#include "core/DescriptorHeap.h"
#include "core/FrameResources.h"
#include "core/Log.h"
#include "core/RootSignatureBuilder.h"
#include "core/ShaderCompiler.h"
#include "scene/Terrain.h"

using namespace DirectX;

namespace si {
namespace {

constexpr float kPi = 3.14159265358979f;

// 40 字节/顶点：世界坐标 12 + 平面法线 12 + 顶点色 16（与 Debris.hlsl VSChunk 一致）
struct ChunkVertex {
    XMFLOAT3 position;
    XMFLOAT3 normal;
    XMFLOAT4 color;
};
static_assert(sizeof(ChunkVertex) == 40, "碎石顶点布局需与 Debris.hlsl 输入布局一致");

// 28 字节/顶点：世界坐标 12 + uv 8 + (alpha, seed) 8
struct DustVertex {
    XMFLOAT3 position;
    XMFLOAT2 uv;
    XMFLOAT2 extra;
};
static_assert(sizeof(DustVertex) == 28, "尘土顶点布局需与 Debris.hlsl 输入布局一致");

// 低模棱锥块（八面体 8 个面）：6 个轴向顶点 × 每面取 X/Y/Z 各一个符号顶点
const XMFLOAT3 kOctaVertex[6] = {
    {1.0f, 0.0f, 0.0f},  {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
    {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f},  {0.0f, 0.0f, -1.0f},
};
const int kOctaFace[8][3] = {
    {0, 2, 4}, {2, 1, 4}, {1, 3, 4}, {3, 0, 4},
    {2, 0, 5}, {1, 2, 5}, {3, 1, 5}, {0, 3, 5},
};
// 每个面的明度抖动：断口/外皮交错，肉眼看是同一块岩石崩下来的碎块
const float kFaceJitter[8] = {1.08f, 0.94f, 1.02f, 0.90f, 1.05f, 0.96f, 1.10f, 0.92f};

constexpr float kDustAlpha = 0.46f;

float Saturate(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

float SmoothStep(float edge0, float edge1, float x) {
    const float t = Saturate((x - edge0) / (edge1 - edge0 > 1e-6f ? edge1 - edge0 : 1e-6f));
    return t * t * (3.0f - 2.0f * t);
}

D3D12_GRAPHICS_PIPELINE_STATE_DESC BasePso(ID3D12RootSignature* root, DXGI_FORMAT rtvFormat) {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = root;
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.FrontCounterClockwise = FALSE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    pso.DepthStencilState.DepthEnable = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    pso.DepthStencilState.StencilEnable = FALSE;
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1;
    pso.RTVFormats[0] = rtvFormat;
    pso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    pso.SampleDesc.Count = 1;
    return pso;
}

}  // namespace

void DebrisPass::Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat) {
    // 根签名与 PropPass / TerrainPass 完全一致：b0 每帧常量 + t0..t2 SRV 表（t1 ramp / t2 CSM）+ 采样器
    {
        RootSignatureBuilder builder;
        builder.AddRootCbv(0, D3D12_SHADER_VISIBILITY_ALL);
        builder.AddSrvTable(0, 3, D3D12_SHADER_VISIBILITY_PIXEL);
        builder.AddStaticSampler(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_WRAP,
                                 D3D12_SHADER_VISIBILITY_PIXEL);
        builder.AddStaticSampler(1, D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT,
                                 D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_SHADER_VISIBILITY_PIXEL, 0,
                                 D3D12_COMPARISON_FUNC_LESS_EQUAL);
        builder.AddStaticSampler(3, D3D12_FILTER_MIN_MAG_MIP_POINT, D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                                 D3D12_SHADER_VISIBILITY_PIXEL);
        m_rootSignature = builder.Build(device, L"DebrisRootSignature",
                                        D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);
    }

    ComPtr<IDxcBlob> chunkVs = compiler.Compile(L"Debris.hlsl", L"VSChunk", compiler.VsProfile());
    ComPtr<IDxcBlob> chunkPs = compiler.Compile(L"Debris.hlsl", L"PSChunk", compiler.PsProfile());
    ComPtr<IDxcBlob> dustVs = compiler.Compile(L"Debris.hlsl", L"VSDust", compiler.VsProfile());
    ComPtr<IDxcBlob> dustPs = compiler.Compile(L"Debris.hlsl", L"PSDust", compiler.PsProfile());

    // 碎石块：不透明、写深度（随后被全屏描边读到，碎块也有墨线，与道具一致）
    {
        D3D12_INPUT_ELEMENT_DESC layout[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        };
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = BasePso(m_rootSignature.Get(), rtvFormat);
        pso.VS = {chunkVs->GetBufferPointer(), chunkVs->GetBufferSize()};
        pso.PS = {chunkPs->GetBufferPointer(), chunkPs->GetBufferSize()};
        pso.InputLayout = {layout, _countof(layout)};
        pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_chunkPso)),
                 "CreateGraphicsPipelineState(DebrisChunk)");
    }

    // 尘土：alpha 混合、深度测试但不写深度（后排土团不会互相切硬边，也不进描边深度）
    {
        D3D12_INPUT_ELEMENT_DESC layout[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 20, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        };
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = BasePso(m_rootSignature.Get(), rtvFormat);
        pso.VS = {dustVs->GetBufferPointer(), dustVs->GetBufferSize()};
        pso.PS = {dustPs->GetBufferPointer(), dustPs->GetBufferSize()};
        pso.InputLayout = {layout, _countof(layout)};
        D3D12_RENDER_TARGET_BLEND_DESC& rt = pso.BlendState.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        rt.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        rt.BlendOp = D3D12_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D12_BLEND_ONE;
        rt.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_dustPso)),
                 "CreateGraphicsPipelineState(DebrisDust)");
    }

    m_chunks.reserve(kMaxChunks);
    m_dust.reserve(kMaxDust);
    LogInfo("碎石粒子 Pass 就绪（低模碎块 + 尘土 billboard；上限 %u 块 / %u 团）", kMaxChunks, kMaxDust);
}

void DebrisPass::Destroy() {
    m_dustPso.Reset();
    m_chunkPso.Reset();
    m_rootSignature.Reset();
}

void DebrisPass::Configure(const Params& params) {
    m_params = params;
    if (m_params.chunkCount > kMaxChunks) m_params.chunkCount = kMaxChunks;
    if (m_params.chunkCount == 0) m_params.chunkCount = 1;
    if (m_params.dustCount > kMaxDust) m_params.dustCount = kMaxDust;
    Clear();
}

void DebrisPass::Clear() {
    m_chunks.clear();
    m_dust.clear();
}

float DebrisPass::NextFloat() {
    // xorshift32：确定性、无第三方依赖，够粒子随机用
    m_rng ^= m_rng << 13;
    m_rng ^= m_rng >> 17;
    m_rng ^= m_rng << 5;
    return static_cast<float>(m_rng & 0x00FFFFFFu) / 16777216.0f;
}

void DebrisPass::PushChunk(const Chunk& c) {
    if (m_chunks.size() >= kMaxChunks) m_chunks.erase(m_chunks.begin());   // 丢最旧的（连续击碎时保新）
    m_chunks.push_back(c);
}

void DebrisPass::PushDust(const Dust& d) {
    if (m_dust.size() >= kMaxDust) m_dust.erase(m_dust.begin());
    m_dust.push_back(d);
}

void DebrisPass::SpawnBurst(float x, float y, float z) {
    const Params& p = m_params;

    for (uint32_t i = 0; i < p.chunkCount; ++i) {
        Chunk c{};

        // 半球外随机方向：竖直分量偏上（0.10~1.0），落点向四周撒开
        const float ang = NextFloat() * 2.0f * kPi;
        const float up = 0.10f + 0.90f * NextFloat();
        const float horiz = std::sqrt(std::fmax(0.0f, 1.0f - up * up));
        XMFLOAT3 dir{std::cos(ang) * horiz, up, std::sin(ang) * horiz};

        // 出生点在岩体内部小球里（半径 0.42 m），看起来像整块崩开
        const float oa = NextFloat() * 2.0f * kPi;
        const float ou = NextFloat() * 2.0f - 1.0f;
        const float oh = std::sqrt(std::fmax(0.0f, 1.0f - ou * ou)) * 0.42f;
        c.pos = XMFLOAT3(x + std::cos(oa) * oh, y + ou * 0.30f, z + std::sin(oa) * oh);

        const float speed = p.speed * (1.0f + p.speedJitter * (NextFloat() * 2.0f - 1.0f));
        c.vel = XMFLOAT3(dir.x * speed, dir.y * speed, dir.z * speed);

        c.size = p.sizeMin + (p.sizeMax - p.sizeMin) * NextFloat();
        // 非均匀形状：随机拉长/压扁，避免一眼看出是同一个八面体
        c.shape = XMFLOAT3(0.80f + 0.70f * NextFloat(), 0.55f + 0.55f * NextFloat(),
                           0.70f + 0.65f * NextFloat());

        const float sa = NextFloat() * 2.0f * kPi;
        const float su = NextFloat() * 2.0f - 1.0f;
        const float sh = std::sqrt(std::fmax(0.0f, 1.0f - su * su));
        c.axis = XMFLOAT3(std::cos(sa) * sh, su, std::sin(sa) * sh);
        c.spin = (2.5f + 7.5f * NextFloat()) * (NextFloat() < 0.5f ? -1.0f : 1.0f);

        c.life = p.life * (1.0f + p.lifeJitter * (NextFloat() * 2.0f - 1.0f));
        if (c.life < 0.15f) c.life = 0.15f;
        c.tone = 0.90f + 0.20f * NextFloat();
        PushChunk(c);
    }

    for (uint32_t i = 0; i < p.dustCount; ++i) {
        Dust d{};
        const float ang = NextFloat() * 2.0f * kPi;
        const float rad = 0.10f + 0.30f * NextFloat();
        d.pos = XMFLOAT3(x + std::cos(ang) * rad, y - 0.30f + 0.35f * NextFloat(), z + std::sin(ang) * rad);
        const float out = 0.30f + 0.55f * NextFloat();
        d.vel = XMFLOAT3(std::cos(ang) * out, p.dustRise * (0.55f + 0.75f * NextFloat()),
                         std::sin(ang) * out);
        d.size = p.dustSize * (0.55f + 0.55f * NextFloat());
        d.life = p.dustLife * (0.85f + 0.35f * NextFloat());
        d.seed = NextFloat();
        d.tone = 0.92f + 0.16f * NextFloat();
        PushDust(d);
    }
}

void DebrisPass::SpawnPickupBurst(float x, float y, float z) {
    // 收集物拾取：同一粒子池里放 12 颗很小的暖金闪屑——上抛为主、寿命短、末尾缩没，
    // 基色取 HDR（>1）过 bloom 阈值，连续拾取时也只是一闪，不会糊成一片。
    constexpr uint32_t kPickupChunks = 12;
    constexpr float kGoldAlbedo[3] = {2.10f, 1.55f, 0.58f};
    for (uint32_t i = 0; i < kPickupChunks; ++i) {
        Chunk c{};
        c.albedo = XMFLOAT3(kGoldAlbedo[0], kGoldAlbedo[1], kGoldAlbedo[2]);

        const float ang = NextFloat() * 2.0f * kPi;
        const float up = 0.25f + 0.75f * NextFloat();
        const float horiz = std::sqrt(std::fmax(0.0f, 1.0f - up * up));
        XMFLOAT3 dir{std::cos(ang) * horiz, up, std::sin(ang) * horiz};

        const float oa = NextFloat() * 2.0f * kPi;
        const float oh = 0.10f * NextFloat();
        c.pos = XMFLOAT3(x + std::cos(oa) * oh, y + 0.10f * (NextFloat() - 0.5f), z + std::sin(oa) * oh);

        const float speed = 1.05f + 0.85f * NextFloat();
        c.vel = XMFLOAT3(dir.x * speed, dir.y * speed, dir.z * speed);

        c.size = 0.022f + 0.020f * NextFloat();
        c.shape = XMFLOAT3(1.0f, 0.70f + 0.55f * NextFloat(), 1.0f);

        const float sa = NextFloat() * 2.0f * kPi;
        const float su = NextFloat() * 2.0f - 1.0f;
        const float sh = std::sqrt(std::fmax(0.0f, 1.0f - su * su));
        c.axis = XMFLOAT3(std::cos(sa) * sh, su, std::sin(sa) * sh);
        c.spin = 4.0f + 8.0f * NextFloat();

        c.life = 0.28f + 0.18f * NextFloat();
        c.tone = 0.95f + 0.30f * NextFloat();
        PushChunk(c);
    }
}

void DebrisPass::Update(float deltaSeconds, const Terrain& terrain) {
    if (deltaSeconds <= 0.0f) return;
    const float dt = deltaSeconds > 0.05f ? 0.05f : deltaSeconds;   // 卡顿帧钳制，避免一帧穿地
    const float gravity = m_params.gravity;

    for (size_t i = 0; i < m_chunks.size();) {
        Chunk& c = m_chunks[i];
        c.age += dt;
        if (c.age >= c.life) {
            m_chunks[i] = m_chunks.back();
            m_chunks.pop_back();
            continue;
        }

        c.vel.y -= gravity * dt;
        c.vel.x *= 1.0f - 0.18f * dt;   // 轻空气阻力（碎块很快减速，不飘得像纸片）
        c.vel.z *= 1.0f - 0.18f * dt;
        c.pos.x += c.vel.x * dt;
        c.pos.y += c.vel.y * dt;
        c.pos.z += c.vel.z * dt;
        c.rot += c.spin * dt;

        // 地面反弹：贴地后迅速失去能量，最后随缩小淡出消失（不做长期躺地残留）
        const float ground = terrain.HeightAt(c.pos.x, c.pos.z) + c.size * 0.45f;
        if (c.pos.y < ground) {
            c.pos.y = ground;
            if (c.vel.y < 0.0f) c.vel.y = -c.vel.y * 0.32f;
            if (c.vel.y < 0.35f) c.vel.y = 0.0f;
            c.vel.x *= 0.70f;
            c.vel.z *= 0.70f;
            c.spin *= 0.60f;
        }
        ++i;
    }

    for (size_t i = 0; i < m_dust.size();) {
        Dust& d = m_dust[i];
        d.age += dt;
        if (d.age >= d.life) {
            m_dust[i] = m_dust.back();
            m_dust.pop_back();
            continue;
        }
        const float drag = 1.0f - 2.0f * dt;   // 尘土迅速减速，只在原地"鼓一团"
        d.vel.x *= drag > 0.0f ? drag : 0.0f;
        d.vel.z *= drag > 0.0f ? drag : 0.0f;
        d.vel.y *= 1.0f - 1.2f * dt;
        d.pos.x += d.vel.x * dt;
        d.pos.y += d.vel.y * dt;
        d.pos.z += d.vel.z * dt;
        ++i;
    }
}

void DebrisPass::BuildVertices(const XMFLOAT3& cameraPos, UploadArena& arena, D3D12_VERTEX_BUFFER_VIEW& chunkVb,
                               uint32_t& chunkVertices, D3D12_VERTEX_BUFFER_VIEW& dustVb,
                               uint32_t& dustVertices) const {
    chunkVb = {};
    chunkVertices = 0;
    dustVb = {};
    dustVertices = 0;

    if (!m_chunks.empty()) {
        std::vector<ChunkVertex> verts;
        verts.reserve(m_chunks.size() * 24);

        for (const Chunk& c : m_chunks) {
            const float t = c.age / c.life;
            const float scale = 1.0f - SmoothStep(0.74f, 1.0f, t);   // 末尾 26% 缩到 0，不留残留
            if (scale <= 0.02f) continue;

            // 轴角旋转（Rodrigues）：把三个基向量转到世界方向
            const float ca = std::cos(c.rot);
            const float sa = std::sin(c.rot);
            const float ax = c.axis.x, ay = c.axis.y, az = c.axis.z;
            const float ct = 1.0f - ca;
            XMFLOAT3 r0{ct * ax * ax + ca, ct * ax * ay + az * sa, ct * ax * az - ay * sa};
            XMFLOAT3 r1{ct * ax * ay - az * sa, ct * ay * ay + ca, ct * ay * az + ax * sa};
            XMFLOAT3 r2{ct * ax * az + ay * sa, ct * ay * az - ax * sa, ct * az * az + ca};

            XMFLOAT3 world[6];
            for (int v = 0; v < 6; ++v) {
                const XMFLOAT3 l{kOctaVertex[v].x * c.shape.x * c.size * scale,
                                 kOctaVertex[v].y * c.shape.y * c.size * scale,
                                 kOctaVertex[v].z * c.shape.z * c.size * scale};
                world[v] = XMFLOAT3(c.pos.x + r0.x * l.x + r1.x * l.y + r2.x * l.z,
                                    c.pos.y + r0.y * l.x + r1.y * l.y + r2.y * l.z,
                                    c.pos.z + r0.z * l.x + r1.z * l.y + r2.z * l.z);
            }

            for (int f = 0; f < 8; ++f) {
                const XMFLOAT3& a = world[kOctaFace[f][0]];
                const XMFLOAT3& b = world[kOctaFace[f][1]];
                const XMFLOAT3& d = world[kOctaFace[f][2]];
                const XMFLOAT3 e1{b.x - a.x, b.y - a.y, b.z - a.z};
                const XMFLOAT3 e2{d.x - a.x, d.y - a.y, d.z - a.z};
                XMFLOAT3 n{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x};
                const float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
                if (len > 1e-8f) {
                    n.x /= len;
                    n.y /= len;
                    n.z /= len;
                }

                const float tone = c.tone * kFaceJitter[f];
                const XMFLOAT4 color{c.albedo.x * tone, c.albedo.y * tone, c.albedo.z * tone, 1.0f};
                const XMFLOAT3 tri[3] = {a, b, d};
                for (const XMFLOAT3& p : tri) {
                    ChunkVertex cv{};
                    cv.position = p;
                    cv.normal = n;
                    cv.color = color;
                    verts.push_back(cv);
                }
            }
        }

        if (!verts.empty()) {
            const uint64_t bytes = static_cast<uint64_t>(verts.size()) * sizeof(ChunkVertex);
            chunkVb.BufferLocation = arena.Write(verts.data(), bytes, 16);
            chunkVb.SizeInBytes = static_cast<UINT>(bytes);
            chunkVb.StrideInBytes = sizeof(ChunkVertex);
            chunkVertices = static_cast<uint32_t>(verts.size());
        }
    }

    if (!m_dust.empty()) {
        std::vector<DustVertex> verts;
        verts.reserve(m_dust.size() * 6);

        const XMVECTOR cam = XMVectorSet(cameraPos.x, cameraPos.y, cameraPos.z, 1.0f);
        const XMVECTOR upWorld = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);

        for (const Dust& d : m_dust) {
            const float t = Saturate(d.age / d.life);
            const float alpha = kDustAlpha * Saturate(t / 0.14f) * (1.0f - SmoothStep(0.55f, 1.0f, t));
            if (alpha < 0.004f) continue;
            const float grow = 0.45f + 0.55f * Saturate(t / 0.80f);
            const float half = d.size * 0.5f * grow;

            // 朝相机的竖直 billboard
            const XMVECTOR center = XMVectorSet(d.pos.x, d.pos.y, d.pos.z, 1.0f);
            const XMVECTOR toCam = XMVectorSubtract(cam, center);
            XMVECTOR right = XMVector3Cross(upWorld, toCam);
            if (XMVectorGetX(XMVector3LengthSq(right)) < 1e-4f) right = XMVectorSet(1.0f, 0.0f, 0.0f, 0.0f);
            right = XMVector3Normalize(right);
            const XMVECTOR up = XMVector3Normalize(XMVector3Cross(toCam, right));

            XMFLOAT3 rightV{};
            XMFLOAT3 upV{};
            XMStoreFloat3(&rightV, right);
            XMStoreFloat3(&upV, up);

            const XMFLOAT2 extra{alpha, d.seed};
            auto push = [&](float sx, float sy, float u, float v) {
                DustVertex vert{};
                vert.position = XMFLOAT3(d.pos.x + rightV.x * half * sx + upV.x * half * sy,
                                         d.pos.y + rightV.y * half * sx + upV.y * half * sy,
                                         d.pos.z + rightV.z * half * sx + upV.z * half * sy);
                vert.uv = XMFLOAT2(u, v);
                vert.extra = extra;
                verts.push_back(vert);
            };
            push(-1.0f, -1.0f, 0.0f, 1.0f);
            push(1.0f, -1.0f, 1.0f, 1.0f);
            push(1.0f, 1.0f, 1.0f, 0.0f);
            push(-1.0f, -1.0f, 0.0f, 1.0f);
            push(1.0f, 1.0f, 1.0f, 0.0f);
            push(-1.0f, 1.0f, 0.0f, 0.0f);
        }

        if (!verts.empty()) {
            const uint64_t bytes = static_cast<uint64_t>(verts.size()) * sizeof(DustVertex);
            dustVb.BufferLocation = arena.Write(verts.data(), bytes, 16);
            dustVb.SizeInBytes = static_cast<UINT>(bytes);
            dustVb.StrideInBytes = sizeof(DustVertex);
            dustVertices = static_cast<uint32_t>(verts.size());
        }
    }
}

void DebrisPass::Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                        D3D12_CPU_DESCRIPTOR_HANDLE rtv, D3D12_CPU_DESCRIPTOR_HANDLE dsv,
                        const D3D12_VERTEX_BUFFER_VIEW& chunkVb, uint32_t chunkVertices,
                        const D3D12_VERTEX_BUFFER_VIEW& dustVb, uint32_t dustVertices, DescriptorHeap& srvHeap,
                        uint32_t srvTableBase, uint32_t width, uint32_t height) {
    if (!m_chunkPso || (chunkVertices == 0 && dustVertices == 0)) return;

    list->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
    D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
    D3D12_RECT scissor{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);

    ID3D12DescriptorHeap* heaps[] = {srvHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRootSignature(m_rootSignature.Get());
    list->SetGraphicsRootConstantBufferView(0, frameConstants);
    list->SetGraphicsRootDescriptorTable(1, srvHeap.Gpu(srvTableBase));
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    if (chunkVertices > 0) {
        list->SetPipelineState(m_chunkPso.Get());
        list->IASetVertexBuffers(0, 1, &chunkVb);
        list->DrawInstanced(chunkVertices, 1, 0, 0);
    }
    if (dustVertices > 0 && m_dustPso) {
        list->SetPipelineState(m_dustPso.Get());
        list->IASetVertexBuffers(0, 1, &dustVb);
        list->DrawInstanced(dustVertices, 1, 0, 0);
    }
}

}  // namespace si
