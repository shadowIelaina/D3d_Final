#include "passes/CollectiblePass.h"

#include <cmath>

#include "core/DescriptorHeap.h"
#include "core/FrameResources.h"
#include "core/Log.h"
#include "core/RootSignatureBuilder.h"
#include "core/ShaderCompiler.h"
#include "core/Uploader.h"
#include "scene/Terrain.h"
#include "world/WorldRuntime.h"

using namespace DirectX;

namespace si {
namespace {

constexpr float kPi = 3.14159265f;

XMFLOAT4 Rgb(float r, float g, float b) { return XMFLOAT4(r, g, b, 0.0f); }  // a = Ramp 行号 0（Cel）

// 与 Props.cpp 的 HeroBuilder 同法的低模小工具（平面法线 + 顶点色 + Cel 行号）
struct Builder {
    std::vector<PropVertex> verts;
    std::vector<uint32_t> indices;

    void PushTri(const XMFLOAT3& a, const XMFLOAT3& b, const XMFLOAT3& c, const XMFLOAT4& col) {
        const XMVECTOR va = XMLoadFloat3(&a), vb = XMLoadFloat3(&b), vc = XMLoadFloat3(&c);
        XMFLOAT3 nf{};
        XMStoreFloat3(&nf, XMVector3Normalize(XMVector3Cross(XMVectorSubtract(vb, va), XMVectorSubtract(vc, va))));
        const uint32_t base = static_cast<uint32_t>(verts.size());
        for (const XMFLOAT3* p : {&a, &b, &c}) {
            PropVertex v{};
            v.position = *p;
            v.normal = nf;
            v.color = col;
            v.extra = XMFLOAT2(0.85f, 0.0f);
            verts.push_back(v);
        }
        indices.insert(indices.end(), {base, base + 1, base + 2});
    }

    void PushQuad(const XMFLOAT3& a, const XMFLOAT3& b, const XMFLOAT3& c, const XMFLOAT3& d,
                  const XMFLOAT4& col) {
        PushTri(a, b, c, col);
        PushTri(a, c, d, col);
    }

    void AddBox(float cx, float cy, float cz, float hx, float hy, float hz, XMFLOAT4 col) {
        const float x0 = cx - hx, x1 = cx + hx, y0 = cy - hy, y1 = cy + hy, z0 = cz - hz, z1 = cz + hz;
        col.x *= 0.94f; col.y *= 0.94f; col.z *= 0.94f;
        XMFLOAT4 dark = col;
        dark.x *= 0.84f; dark.y *= 0.84f; dark.z *= 0.84f;
        PushQuad(XMFLOAT3(x0,y0,z1), XMFLOAT3(x1,y0,z1), XMFLOAT3(x1,y1,z1), XMFLOAT3(x0,y1,z1), col);
        PushQuad(XMFLOAT3(x1,y0,z0), XMFLOAT3(x0,y0,z0), XMFLOAT3(x0,y1,z0), XMFLOAT3(x1,y1,z0), col);
        PushQuad(XMFLOAT3(x1,y0,z1), XMFLOAT3(x1,y0,z0), XMFLOAT3(x1,y1,z0), XMFLOAT3(x1,y1,z1), col);
        PushQuad(XMFLOAT3(x0,y0,z0), XMFLOAT3(x0,y0,z1), XMFLOAT3(x0,y1,z1), XMFLOAT3(x0,y1,z0), col);
        PushQuad(XMFLOAT3(x0,y1,z1), XMFLOAT3(x1,y1,z1), XMFLOAT3(x1,y1,z0), XMFLOAT3(x0,y1,z0), col);
        PushQuad(XMFLOAT3(x0,y0,z0), XMFLOAT3(x1,y0,z0), XMFLOAT3(x1,y0,z1), XMFLOAT3(x0,y0,z1), dark);
    }

    // Y 轴（可锥化）圆柱：r0 = 底半径，r1 = 顶半径
    void AddTaperY(float cx, float y0, float cz, float r0, float r1, float y1, int sides, XMFLOAT4 col,
                   bool capTop, bool capBottom) {
        for (int i = 0; i < sides; ++i) {
            const float a0 = 6.2831853f * static_cast<float>(i) / sides;
            const float a1 = 6.2831853f * static_cast<float>(i + 1) / sides;
            const float c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
            const float am = 0.5f * (a0 + a1);
            const float slope = (r0 - r1) / (y1 > y0 + 1e-5f ? y1 - y0 : 1e-5f);
            const float inv = 1.0f / std::sqrt(1.0f + slope * slope);
            const XMFLOAT3 n(std::cos(am) * inv, slope * inv, std::sin(am) * inv);
            const uint32_t base = static_cast<uint32_t>(verts.size());
            const XMFLOAT3 p[4] = {{cx + c0 * r0, y0, cz + s0 * r0}, {cx + c1 * r0, y0, cz + s1 * r0},
                                   {cx + c1 * r1, y1, cz + s1 * r1}, {cx + c0 * r1, y1, cz + s0 * r1}};
            for (int k = 0; k < 4; ++k) {
                PropVertex v{};
                v.position = p[k];
                v.normal = n;
                v.color = col;
                v.extra = XMFLOAT2(0.55f, 0.0f);
                verts.push_back(v);
            }
            indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            if (capTop) PushTri(p[3], p[2], XMFLOAT3(cx, y1, cz), col);
            if (capBottom) PushTri(p[1], p[0], XMFLOAT3(cx, y0, cz), col);
        }
    }

    // X 轴圆柱（漂流木 / 卷轴类）
    void AddLogX(float cx, float cy, float cz, float halfLen, float r, int sides, XMFLOAT4 col) {
        const float x0 = cx - halfLen, x1 = cx + halfLen;
        for (int i = 0; i < sides; ++i) {
            const float a0 = 6.2831853f * static_cast<float>(i) / sides;
            const float a1 = 6.2831853f * static_cast<float>(i + 1) / sides;
            const float c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
            const float am = 0.5f * (a0 + a1);
            const XMFLOAT3 n(0.0f, std::cos(am), std::sin(am));
            const uint32_t base = static_cast<uint32_t>(verts.size());
            const XMFLOAT3 p[4] = {{x0, cy + c0 * r, cz + s0 * r}, {x1, cy + c0 * r, cz + s0 * r},
                                   {x1, cy + c1 * r, cz + s1 * r}, {x0, cy + c1 * r, cz + s1 * r}};
            for (int k = 0; k < 4; ++k) {
                PropVertex v{};
                v.position = p[k];
                v.normal = n;
                v.color = col;
                v.extra = XMFLOAT2(0.88f, 0.0f);
                verts.push_back(v);
            }
            indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        }
        // 两端封口（圆盘扇形）
        for (int side = 0; side < 2; ++side) {
            const float x = side == 0 ? x0 : x1;
            const XMFLOAT3 center(x, cy, cz);
            for (int i = 0; i < sides; ++i) {
                const float a0 = 6.2831853f * static_cast<float>(i) / sides;
                const float a1 = 6.2831853f * static_cast<float>(i + 1) / sides;
                const XMFLOAT3 p0(x, cy + std::cos(a0) * r, cz + std::sin(a0) * r);
                const XMFLOAT3 p1(x, cy + std::cos(a1) * r, cz + std::sin(a1) * r);
                if (side == 0) PushTri(center, p1, p0, col);
                else PushTri(center, p0, p1, col);
            }
        }
    }

    void AddSphere(float cx, float cy, float cz, float r, int stacks, int slices, XMFLOAT4 col) {
        for (int i = 0; i < stacks; ++i) {
            const float t0 = kPi * static_cast<float>(i) / stacks - 1.5707963f;
            const float t1 = kPi * static_cast<float>(i + 1) / stacks - 1.5707963f;
            for (int j = 0; j < slices; ++j) {
                const float a0 = 6.2831853f * static_cast<float>(j) / slices;
                const float a1 = 6.2831853f * static_cast<float>(j + 1) / slices;
                XMFLOAT3 p[4], n[4];
                const float ta[2] = {t0, t1}, aa[2] = {a0, a1};
                for (int k = 0; k < 4; ++k) {
                    const float t = ta[k >> 1], a = aa[k & 1];
                    const float nx = std::cos(t) * std::cos(a), ny = std::sin(t), nz = std::cos(t) * std::sin(a);
                    p[k] = XMFLOAT3(cx + nx * r, cy + ny * r, cz + nz * r);
                    n[k] = XMFLOAT3(nx, ny, nz);
                }
                const uint32_t base = static_cast<uint32_t>(verts.size());
                for (int k = 0; k < 4; ++k) {
                    PropVertex v{};
                    v.position = p[k];
                    v.normal = n[k];
                    v.color = col;
                    v.extra = XMFLOAT2(0.70f, 0.0f);
                    verts.push_back(v);
                }
                indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            }
        }
    }
};

// ── 8 件造型（局部空间：底面中心在 y=0，朝 +Z；实例统一缩放 + 悬浮） ──
void BuildSeaglass(Builder& b) {
    // 海玻璃：不规则扁双锥（5 边中环 + 上下尖顶），低粗糙度读成打磨过的玻璃
    const XMFLOAT4 lit = Rgb(0.46f, 0.88f, 0.80f);
    const XMFLOAT4 dim = Rgb(0.32f, 0.74f, 0.70f);
    const float rad[5] = {0.17f, 0.143f, 0.185f, 0.152f, 0.163f};
    XMFLOAT3 ring[5];
    for (int i = 0; i < 5; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / 5.0f + 0.35f;
        ring[i] = XMFLOAT3(std::cos(a) * rad[i], 0.13f, std::sin(a) * rad[i]);
    }
    const XMFLOAT3 bot(0.0f, 0.01f, 0.0f), top(0.012f, 0.29f, -0.008f);
    for (int i = 0; i < 5; ++i) {
        const XMFLOAT3& p0 = ring[i];
        const XMFLOAT3& p1 = ring[(i + 1) % 5];
        b.PushTri(bot, p1, p0, dim);
        b.PushTri(top, p0, p1, lit);
    }
    for (PropVertex& v : b.verts) v.extra = XMFLOAT2(0.30f, 0.04f);
}

void BuildShell(Builder& b) {
    // 贝壳：扇形肋 + 铰链小块，米白/浅粉交替
    const XMFLOAT4 cream = Rgb(0.99f, 0.90f, 0.84f);
    const XMFLOAT4 pink = Rgb(0.93f, 0.70f, 0.70f);
    const XMFLOAT4 deep = Rgb(0.80f, 0.55f, 0.55f);
    constexpr int kRibs = 7;
    XMFLOAT3 tip[kRibs + 1];
    for (int i = 0; i <= kRibs; ++i) {
        const float t = static_cast<float>(i) / kRibs;
        const float a = -1.15f + 2.30f * t;
        const float r = 0.30f;
        tip[i] = XMFLOAT3(std::sin(a) * r, 0.05f + 0.11f * std::cos(a), std::cos(a) * r * 0.86f);
    }
    const XMFLOAT3 hinge(0.0f, 0.03f, 0.0f);
    for (int i = 0; i < kRibs; ++i) {
        b.PushTri(hinge, tip[i], tip[i + 1], (i % 2) ? pink : cream);
    }
    b.AddSphere(0.0f, 0.025f, 0.02f, 0.05f, 2, 6, deep);
}

void BuildDriftwood(Builder& b) {
    // 漂流木：两段带弯折的灰褐色原木 + 一截断枝
    const XMFLOAT4 wood = Rgb(0.62f, 0.55f, 0.44f);
    const XMFLOAT4 woodD = Rgb(0.50f, 0.44f, 0.35f);
    b.AddLogX(-0.13f, 0.10f, 0.0f, 0.17f, 0.085f, 6, wood);
    b.AddLogX(0.14f, 0.125f, 0.025f, 0.14f, 0.070f, 6, woodD);
    b.AddBox(0.06f, 0.21f, 0.05f, 0.028f, 0.062f, 0.028f, woodD);
}

void BuildBell(Builder& b) {
    // 铃铛：喇叭口 + 顶部提手球 + 铃舌，HDR 偏金
    const XMFLOAT4 gold = Rgb(0.98f, 0.80f, 0.34f);
    const XMFLOAT4 goldD = Rgb(0.74f, 0.56f, 0.22f);
    b.AddTaperY(0.0f, 0.02f, 0.0f, 0.15f, 0.085f, 0.24f, 10, gold, false, true);
    b.AddTaperY(0.0f, 0.24f, 0.0f, 0.085f, 0.045f, 0.30f, 10, goldD, true, false);
    b.AddSphere(0.0f, 0.325f, 0.0f, 0.045f, 2, 6, goldD);
    b.AddBox(0.0f, 0.045f, 0.0f, 0.032f, 0.032f, 0.032f, goldD);
    for (PropVertex& v : b.verts) v.extra.y = 0.10f;   // 微微自发光，逆光也能看出金色
}

void BuildOmamori(Builder& b) {
    // 御守：红布袋 + 金色边饰与顶结
    const XMFLOAT4 red = Rgb(0.84f, 0.24f, 0.26f);
    const XMFLOAT4 gold = Rgb(0.95f, 0.78f, 0.36f);
    b.AddBox(0.0f, 0.17f, 0.0f, 0.105f, 0.15f, 0.038f, red);
    b.AddBox(0.0f, 0.20f, 0.040f, 0.095f, 0.016f, 0.006f, gold);
    b.AddBox(0.0f, 0.035f, 0.0f, 0.09f, 0.018f, 0.034f, gold);
    b.AddTaperY(0.0f, 0.31f, 0.0f, 0.030f, 0.018f, 0.365f, 6, gold, true, false);
}

void BuildJizo(Builder& b) {
    // 小神像：圆头石身 + 红围兜 + 底座
    const XMFLOAT4 stone = Rgb(0.70f, 0.68f, 0.64f);
    const XMFLOAT4 stoneD = Rgb(0.55f, 0.53f, 0.50f);
    const XMFLOAT4 red = Rgb(0.82f, 0.30f, 0.28f);
    b.AddBox(0.0f, 0.022f, 0.0f, 0.155f, 0.022f, 0.135f, stoneD);
    b.AddTaperY(0.0f, 0.04f, 0.0f, 0.125f, 0.095f, 0.27f, 8, stone, true, false);
    b.AddSphere(0.0f, 0.345f, 0.0f, 0.095f, 3, 8, stone);
    b.AddBox(0.0f, 0.235f, 0.098f, 0.072f, 0.055f, 0.012f, red);
    b.AddSphere(0.0f, 0.435f, 0.0f, 0.026f, 2, 6, stoneD);
}

void BuildCoin(Builder& b) {
    // 旧铜钱：带方孔的扁圆盘 + 面纹
    const XMFLOAT4 bronze = Rgb(0.78f, 0.60f, 0.29f);
    const XMFLOAT4 bronzeD = Rgb(0.55f, 0.40f, 0.19f);
    const XMFLOAT4 hole = Rgb(0.22f, 0.18f, 0.13f);
    b.AddTaperY(0.0f, 0.0f, 0.0f, 0.16f, 0.16f, 0.04f, 14, bronze, true, true);
    b.AddBox(0.0f, 0.044f, 0.0f, 0.044f, 0.006f, 0.044f, hole);
    b.AddBox(0.0f, -0.004f, 0.0f, 0.044f, 0.006f, 0.044f, hole);
    b.AddBox(0.0f, 0.044f, 0.118f, 0.05f, 0.005f, 0.014f, bronzeD);
    b.AddBox(0.0f, 0.044f, -0.118f, 0.05f, 0.005f, 0.014f, bronzeD);
}

void BuildMapFragment(Builder& b) {
    // 海图碎片：微微翘起的羊皮纸 + 卷边 + 墨线
    const XMFLOAT4 parch = Rgb(0.96f, 0.91f, 0.75f);
    const XMFLOAT4 parchD = Rgb(0.80f, 0.72f, 0.55f);
    const XMFLOAT4 ink = Rgb(0.34f, 0.58f, 0.60f);
    b.PushQuad(XMFLOAT3(-0.18f, 0.055f, -0.15f), XMFLOAT3(0.18f, 0.095f, -0.13f),
               XMFLOAT3(0.16f, 0.135f, 0.13f), XMFLOAT3(-0.20f, 0.085f, 0.15f), parch);
    b.AddLogX(0.0f, 0.135f, 0.155f, 0.17f, 0.032f, 6, parchD);
    b.AddBox(0.0f, 0.118f, 0.0f, 0.062f, 0.004f, 0.013f, ink);
    b.AddBox(-0.02f, 0.108f, -0.075f, 0.045f, 0.004f, 0.010f, ink);
}

}  // namespace

void CollectiblePass::BuildShape(uint32_t index) {
    Builder b;
    switch (index) {
        case 0: BuildSeaglass(b); break;
        case 1: BuildShell(b); break;
        case 2: BuildDriftwood(b); break;
        case 3: BuildBell(b); break;
        case 4: BuildOmamori(b); break;
        case 5: BuildJizo(b); break;
        case 6: BuildCoin(b); break;
        default: BuildMapFragment(b); break;
    }
    Shape s;
    s.indexOffset = static_cast<uint32_t>(m_meshIndices.size());
    s.indexCount = static_cast<uint32_t>(b.indices.size());
    // 收集物统一给一点自发光（0.05），逆光/密草里也能认出"这里有东西"；铃铛保留更强的 0.10
    for (PropVertex& v : b.verts) v.extra.y = v.extra.y > 0.05f ? v.extra.y : 0.05f;
    m_meshVerts.insert(m_meshVerts.end(), b.verts.begin(), b.verts.end());
    m_meshIndices.insert(m_meshIndices.end(), b.indices.begin(), b.indices.end());
    m_shapes.push_back(s);
    m_triangles += s.indexCount / 3;
}

void CollectiblePass::BuildMeshes() {
    m_shapes.clear();
    m_meshVerts.clear();
    m_meshIndices.clear();
    m_triangles = 0;
    m_shapes.reserve(kMaxCollectibles);
    for (uint32_t i = 0; i < kMaxCollectibles; ++i) BuildShape(i);
}

void CollectiblePass::Create(ID3D12Device* device, ShaderCompiler& compiler, DXGI_FORMAT rtvFormat,
                             Uploader& uploader) {
    // ── 根签名：与 PropPass / TerrainPass 完全一致（共用 b0 + t0..t2 SRV 表 + s0/s1/s3 采样器） ──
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
        m_rootSignature = builder.Build(device, L"CollectibleRootSignature",
                                        D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);
    }

    // 复用道具着色器：同一套 StylizedShade（Ramp 行 0 Cel）+ 距离雾 + inverted-hull 墨线
    ComPtr<IDxcBlob> vsBlob = compiler.Compile(L"Prop.hlsl", L"VSMain", compiler.VsProfile());
    ComPtr<IDxcBlob> psBlob = compiler.Compile(L"Prop.hlsl", L"PSMain", compiler.PsProfile());
    ComPtr<IDxcBlob> outlineVs = compiler.Compile(L"Prop.hlsl", L"VSOutline", compiler.VsProfile());
    ComPtr<IDxcBlob> outlinePs = compiler.Compile(L"Prop.hlsl", L"PSOutline", compiler.PsProfile());

    D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 40, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"INSTPOS", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTYAW", 0, DXGI_FORMAT_R32_FLOAT, 1, 12, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTSCALE", 0, DXGI_FORMAT_R32_FLOAT, 1, 16, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTBOB", 0, DXGI_FORMAT_R32_FLOAT, 1, 20, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTSWAY", 0, DXGI_FORMAT_R32_FLOAT, 1, 24, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTTINT", 0, DXGI_FORMAT_R32_FLOAT, 1, 28, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTOUTLINE", 0, DXGI_FORMAT_R32_FLOAT, 1, 32, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
    };

    auto basePso = [&](ID3D12RootSignature* root) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = root;
        pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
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
    };

    {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = basePso(m_rootSignature.Get());
        pso.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
        pso.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};
        pso.InputLayout = {layout, _countof(layout)};
        SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_pso)),
                 "CreateGraphicsPipelineState(Collectible)");
    }
    {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = basePso(m_rootSignature.Get());
        pso.VS = {outlineVs->GetBufferPointer(), outlineVs->GetBufferSize()};
        pso.PS = {outlinePs->GetBufferPointer(), outlinePs->GetBufferSize()};
        pso.InputLayout = {layout, _countof(layout)};
        pso.RasterizerState.CullMode = D3D12_CULL_MODE_FRONT;
        pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        SI_CHECK(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_outlinePso)),
                 "CreateGraphicsPipelineState(CollectibleOutline)");
    }

    // ── 静态网格（一次上传；实例数据每帧走上传竞技场） ──
    if (m_shapes.empty()) BuildMeshes();
    const uint64_t vbBytes = static_cast<uint64_t>(m_meshVerts.size()) * sizeof(PropVertex);
    const uint64_t ibBytes = static_cast<uint64_t>(m_meshIndices.size()) * sizeof(uint32_t);
    {
        const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
        const D3D12_RESOURCE_DESC desc = BufferDesc(vbBytes);
        SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                 D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                 IID_PPV_ARGS(&m_meshVb)),
                 "CreateCommittedResource(CollectibleVb)");
        uploader.UploadBuffer(m_meshVb.Get(), m_meshVerts.data(), vbBytes, 0,
                              D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
        const D3D12_RESOURCE_DESC idesc = BufferDesc(ibBytes);
        SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &idesc,
                                                 D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                 IID_PPV_ARGS(&m_meshIb)),
                 "CreateCommittedResource(CollectibleIb)");
        uploader.UploadBuffer(m_meshIb.Get(), m_meshIndices.data(), ibBytes, 0,
                              D3D12_RESOURCE_STATE_INDEX_BUFFER);
    }
    m_meshVbView.BufferLocation = m_meshVb->GetGPUVirtualAddress();
    m_meshVbView.SizeInBytes = static_cast<UINT>(vbBytes);
    m_meshVbView.StrideInBytes = sizeof(PropVertex);
    m_meshIbView.BufferLocation = m_meshIb->GetGPUVirtualAddress();
    m_meshIbView.SizeInBytes = static_cast<UINT>(ibBytes);
    m_meshIbView.Format = DXGI_FORMAT_R32_UINT;

    LogInfo("收集物 Pass 就绪：%u 件低模（%u 三角，程序化形状 + 道具同源 Ramp/描边）",
            static_cast<uint32_t>(m_shapes.size()), m_triangles);
}

void CollectiblePass::Destroy() {
    m_outlinePso.Reset();
    m_pso.Reset();
    m_rootSignature.Reset();
    m_meshVb.Reset();
    m_meshIb.Reset();
    m_meshVbView = {};
    m_meshIbView = {};
}

void CollectiblePass::Reset() {
    m_items.clear();
    m_pendingBursts.clear();
}

void CollectiblePass::Update(float deltaSeconds, float timeSeconds, const WorldRuntime& world,
                             const Terrain& terrain) {
    const float dt = deltaSeconds > 0.05f ? 0.05f : (deltaSeconds > 0.0f ? deltaSeconds : 0.0f);
    const size_t count = world.CollectibleCount();
    if (count > kMaxCollectibles && m_items.size() < count) {
        LogWarn("收集物 %zu 个超过可视上限 %u，多余的只保留数据不绘制", count, kMaxCollectibles);
    }
    if (m_items.size() < count) m_items.resize(count);

    for (size_t i = 0; i < count; ++i) {
        Item& it = m_items[i];
        if (!it.bound) {
            const CollectibleDesc& c = world.Collectible(static_cast<uint16_t>(i));
            it.bound = true;
            it.x = c.pos.x;
            it.z = c.pos.z;
            it.phase = static_cast<float>(i) * 0.85f;
            it.baseScale = 1.85f + 0.08f * static_cast<float>(i % 3);   // 轻微大小差，避免整齐划一
            it.inst = PropInstance{};
            it.inst.bob = 0.0f;
            it.inst.sway = 0.0f;
            it.inst.tint = 0.42f + 0.05f * static_cast<float>(i % 4);
            it.inst.outline = 1.15f;
        }

        // 拾取那一帧：开始缩没 + 交给 Renderer 播一小簇碎屑
        if (world.IsCollected(static_cast<uint16_t>(i)) && !it.collected) {
            it.collected = true;
            it.shrink = 0.0f;
            m_pendingBursts.push_back(Burst{it.x, it.y + 0.16f, it.z});
        }

        const float ground = terrain.HeightAt(it.x, it.z);
        const float bob = 0.055f * std::sin(timeSeconds * 1.5f + it.phase);
        it.y = ground + kHoverHeight + bob;

        float scale = it.baseScale;
        if (it.collected) {
            if (it.shrink < kShrinkSeconds) {
                it.shrink += dt;
                if (it.shrink > kShrinkSeconds) it.shrink = kShrinkSeconds;
            }
            const float t = it.shrink / kShrinkSeconds;
            const float k = 1.0f - t * t * (3.0f - 2.0f * t);
            scale *= k;
            it.y += 0.30f * t;   // 缩没时微微上浮
            if (scale < 0.02f) {
                it.hidden = true;
                scale = 0.0f;
            }
        }

        it.inst.position = XMFLOAT3(it.x, it.y, it.z);
        it.inst.yaw = timeSeconds * 0.55f + it.phase;   // 缓慢自转
        it.inst.scale = it.hidden ? 0.0f : scale;
    }

    // 世界里已不存在的点（换岛后条目变少）：不绘制
    for (size_t i = count; i < m_items.size(); ++i) m_items[i].inst.scale = 0.0f;
}

uint32_t CollectiblePass::VisibleCount() const {
    uint32_t n = 0;
    for (const Item& it : m_items) {
        if (it.bound && !it.hidden && it.inst.scale > 0.01f) ++n;
    }
    return n;
}

uint32_t CollectiblePass::TriangleCount() const {
    if (m_shapes.empty()) return 0;
    uint32_t tris = 0;
    for (size_t i = 0; i < m_shapes.size() && i < m_items.size(); ++i) {
        const Item& it = m_items[i];
        if (!it.bound || it.hidden || it.inst.scale <= 0.01f) continue;
        tris += m_shapes[i].indexCount / 3;
    }
    return tris;
}

uint32_t CollectiblePass::DrawCallCount(bool outline) const {
    const uint32_t n = VisibleCount();
    return outline ? n * 2u : n;
}

void CollectiblePass::Render(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
                             D3D12_CPU_DESCRIPTOR_HANDLE rtv, D3D12_CPU_DESCRIPTOR_HANDLE dsv,
                             UploadArena& arena, DescriptorHeap& srvHeap, uint32_t srvTableBase,
                             uint32_t width, uint32_t height, bool drawOutline) {
    if (!m_pso || m_items.empty() || VisibleCount() == 0) return;

    // 每帧实例数据：固定 8 份（下标与形状一一对应），隐藏的写 scale=0 且不出现在 Draw 循环里
    PropInstance instances[kMaxCollectibles]{};
    const uint32_t slots = static_cast<uint32_t>(m_items.size() < kMaxCollectibles ? m_items.size()
                                                                                  : kMaxCollectibles);
    for (uint32_t i = 0; i < slots; ++i) {
        instances[i] = m_items[i].inst;
        if (!m_items[i].bound || m_items[i].hidden) instances[i].scale = 0.0f;
    }
    const uint64_t instBytes = static_cast<uint64_t>(kMaxCollectibles) * sizeof(PropInstance);
    const D3D12_GPU_VIRTUAL_ADDRESS instAddr = arena.Write(instances, instBytes, 16);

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

    auto drawAll = [&]() {
        for (uint32_t i = 0; i < slots; ++i) {
            const Item& it = m_items[i];
            if (!it.bound || it.hidden || it.inst.scale <= 0.01f) continue;
            const Shape& s = m_shapes[i];
            D3D12_VERTEX_BUFFER_VIEW vbs[2] = {m_meshVbView, m_meshVbView};
            vbs[1].BufferLocation = instAddr + static_cast<uint64_t>(i) * sizeof(PropInstance);
            vbs[1].SizeInBytes = sizeof(PropInstance);
            vbs[1].StrideInBytes = sizeof(PropInstance);
            D3D12_INDEX_BUFFER_VIEW ib = m_meshIbView;
            ib.BufferLocation += static_cast<uint64_t>(s.indexOffset) * sizeof(uint32_t);
            ib.SizeInBytes = s.indexCount * static_cast<UINT>(sizeof(uint32_t));
            list->IASetVertexBuffers(0, 2, vbs);
            list->IASetIndexBuffer(&ib);
            list->DrawIndexedInstanced(s.indexCount, 1, 0, 0, 0);
        }
    };

    list->SetPipelineState(m_pso.Get());
    drawAll();

    if (drawOutline && m_outlinePso) {
        list->SetPipelineState(m_outlinePso.Get());
        drawAll();
    }
}

}  // namespace si
