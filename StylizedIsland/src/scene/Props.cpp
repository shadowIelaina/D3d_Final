#include "scene/Props.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

#include "core/Log.h"
#include "core/Uploader.h"
#include "gameplay/HeroAnim.h"   // P1.5：kHeroVertexCount / kHeroFrameCount（与 hero.sihero、HLSL 宏同步）
#include "gameplay/Slime.h"      // 批次32：支线蓝色史莱姆状态（SyncSlimes 读）
#include "scene/Terrain.h"
#include "scene/Vegetation.h"
#include "world/WorldRuntime.h"

using namespace DirectX;

namespace si {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kOutlineWidth = 0.022f;  // 描边基准宽度（米），乘实例 outline 系数与缩放

struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed ? seed : 1u) {}
    uint32_t Next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    float Unit() { return static_cast<float>(Next() & 0xFFFFFFu) / 16777216.0f; }
    float Range(float a, float b) { return a + (b - a) * Unit(); }
};

template <typename Fn>
void ScanGrid(const Terrain& terrain, float radius, float step, Fn&& fn) {
    for (float z = -radius; z <= radius; z += step) {
        for (float x = -radius; x <= radius; x += step) {
            if (x * x + z * z > radius * radius) continue;
            const float h = terrain.HeightAt(x, z);
            fn(x, z, h, terrain.NormalAt(x, z), terrain.SplatAt(x, z));
        }
    }
}

float Dist2D(float ax, float az, float bx, float bz) {
    const float dx = ax - bx;
    const float dz = az - bz;
    return std::sqrt(dx * dx + dz * dz);
}

bool NearVegetation(const Vegetation& veg, float x, float z, float treeR, float bushR, float rockR) {
    for (const VegetationInstance& t : veg.Instances(VegKind::Tree)) {
        const float r = treeR * t.scale;
        const float dx = x - t.position.x, dz = z - t.position.z;
        if (dx * dx + dz * dz < r * r) return true;
    }
    for (const VegetationInstance& b : veg.Instances(VegKind::Bush)) {
        const float r = bushR * b.scale;
        const float dx = x - b.position.x, dz = z - b.position.z;
        if (dx * dx + dz * dz < r * r) return true;
    }
    for (const VegetationInstance& k : veg.Instances(VegKind::Rock)) {
        const float r = rockR * k.scale;
        const float dx = x - k.position.x, dz = z - k.position.z;
        if (dx * dx + dz * dz < r * r) return true;
    }
    return false;
}

}  // namespace

// ─────────────────────────────────────────────────────────────
// 读 assets/props.siprop
// ─────────────────────────────────────────────────────────────
bool Props::Load(const std::wstring& path) {
    m_meshes.clear();
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        LogWarn("道具文件打开失败: %ls", path.c_str());
        return false;
    }

    char magic[8] = {};
    in.read(magic, 8);
    if (!in || std::memcmp(magic, "SIPROP1\n", 8) != 0) {
        LogWarn("道具文件头不匹配: %ls", path.c_str());
        return false;
    }
    uint32_t version = 0, count = 0;
    in.read(reinterpret_cast<char*>(&version), 4);
    in.read(reinterpret_cast<char*>(&count), 4);
    if (!in || version != 1 || count == 0 || count > 256) {
        LogWarn("道具文件版本/数量异常: version=%u count=%u", version, count);
        return false;
    }

    m_meshes.resize(count);
    uint32_t totalTris = 0;
    for (uint32_t i = 0; i < count; ++i) {
        MeshData& m = m_meshes[i];
        uint32_t nameLen = 0;
        in.read(reinterpret_cast<char*>(&nameLen), 4);
        if (!in || nameLen == 0 || nameLen > 64) return false;
        m.info.name.resize(nameLen);
        in.read(m.info.name.data(), nameLen);

        uint32_t vc = 0, ic = 0;
        in.read(reinterpret_cast<char*>(&vc), 4);
        in.read(reinterpret_cast<char*>(&ic), 4);
        float bmin[3] = {}, bmax[3] = {};
        in.read(reinterpret_cast<char*>(bmin), 12);
        in.read(reinterpret_cast<char*>(bmax), 12);
        if (!in || vc == 0 || ic == 0 || ic % 3 != 0) return false;

        m.verts.resize(vc);
        in.read(reinterpret_cast<char*>(m.verts.data()), static_cast<std::streamsize>(vc) * sizeof(PropVertex));
        m.indices.resize(ic);
        in.read(reinterpret_cast<char*>(m.indices.data()), static_cast<std::streamsize>(ic) * sizeof(uint32_t));
        if (!in) return false;

        m.info.bboxMin = XMFLOAT3(bmin[0], bmin[1], bmin[2]);
        m.info.bboxMax = XMFLOAT3(bmax[0], bmax[1], bmax[2]);
        m.info.triangleCount = ic / 3;
        totalTris += m.info.triangleCount;
    }
    LogInfo("道具模型就绪：%u 件 / %u 三角（%ls）", count, totalTris, path.c_str());
    AppendHeroMesh();  // A-07：程序化 Q 版主角（运行时网格，PlayerPose 驱动）
    AppendInteractableMeshes();  // P1 V-08：交互物实体程序化网格（rock_block / stone_block / lantern_glow）
    AppendJumpMeshes();          // 批次2：跳跃平台/神导光柱程序化网格（jump_step / bridge_deck / beacon_beam）
    return true;
}

int Props::FindMesh(const char* name) const {
    for (uint32_t i = 0; i < m_meshes.size(); ++i) {
        if (m_meshes[i].info.name == name) return static_cast<int>(i);
    }
    return -1;
}

// ── A-07：hero 程序化网格的小工具（平面着色低模，风格与 siprop 道具一致） ──
namespace {

struct HeroBuilder {
    std::vector<PropVertex> verts;
    std::vector<uint32_t> indices;

    void PushTri(const XMFLOAT3& a, const XMFLOAT3& b, const XMFLOAT3& c, const XMFLOAT4& col) {
        // 平面法线
        XMVECTOR va = XMLoadFloat3(&a), vb = XMLoadFloat3(&b), vc = XMLoadFloat3(&c);
        XMVECTOR n = XMVector3Normalize(XMVector3Cross(XMVectorSubtract(vb, va), XMVectorSubtract(vc, va)));
        XMFLOAT3 nf{};
        XMStoreFloat3(&nf, n);
        const uint32_t base = static_cast<uint32_t>(verts.size());
        for (const XMFLOAT3* p : {&a, &b, &c}) {
            PropVertex v{};
            v.position = *p;
            v.normal = nf;
            v.color = col;
            v.extra = XMFLOAT2(0.85f, 0.0f);  // roughness / 自发光
            verts.push_back(v);
        }
        indices.insert(indices.end(), {base, base + 1, base + 2});
    }

    void PushQuad(const XMFLOAT3& a, const XMFLOAT3& b, const XMFLOAT3& c, const XMFLOAT3& d,
                  const XMFLOAT4& col) {
        PushTri(a, b, c, col);
        PushTri(a, c, d, col);
    }

    // 轴对齐盒子（12 tri，平面法线）
    void AddBox(float cx, float cy, float cz, float hx, float hy, float hz, XMFLOAT4 col) {
        const float x0 = cx - hx, x1 = cx + hx, y0 = cy - hy, y1 = cy + hy, z0 = cz - hz, z1 = cz + hz;
        // 微调顶点色做简易 AO：越低越暗
        col.x *= 0.94f; col.y *= 0.94f; col.z *= 0.94f;
        XMFLOAT4 dark = col; dark.x *= 0.82f; dark.y *= 0.82f; dark.z *= 0.82f;
        PushQuad(XMFLOAT3(x0,y0,z1), XMFLOAT3(x1,y0,z1), XMFLOAT3(x1,y1,z1), XMFLOAT3(x0,y1,z1), col);  // +Z
        PushQuad(XMFLOAT3(x1,y0,z0), XMFLOAT3(x0,y0,z0), XMFLOAT3(x0,y1,z0), XMFLOAT3(x1,y1,z0), col);  // -Z
        PushQuad(XMFLOAT3(x1,y0,z1), XMFLOAT3(x1,y0,z0), XMFLOAT3(x1,y1,z0), XMFLOAT3(x1,y1,z1), col);  // +X
        PushQuad(XMFLOAT3(x0,y0,z0), XMFLOAT3(x0,y0,z1), XMFLOAT3(x0,y1,z1), XMFLOAT3(x0,y1,z0), col);  // -X
        PushQuad(XMFLOAT3(x0,y1,z1), XMFLOAT3(x1,y1,z1), XMFLOAT3(x1,y1,z0), XMFLOAT3(x0,y1,z0), col);  // +Y
        PushQuad(XMFLOAT3(x0,y0,z0), XMFLOAT3(x1,y0,z0), XMFLOAT3(x1,y0,z1), XMFLOAT3(x0,y0,z1), dark); // -Y
    }

    // Y 轴圆柱（侧面径向平滑法线；可选顶/底盖）
    void AddCylinderY(float cx, float cy, float cz, float r, float h, int sides, XMFLOAT4 col,
                      bool capTop, bool capBottom) {
        const float y0 = cy - h * 0.5f, y1 = cy + h * 0.5f;
        for (int i = 0; i < sides; ++i) {
            const float a0 = 6.2831853f * static_cast<float>(i) / sides;
            const float a1 = 6.2831853f * static_cast<float>(i + 1) / sides;
            const float c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
            const uint32_t base = static_cast<uint32_t>(verts.size());
            const XMFLOAT3 p[4] = {{cx + c0 * r, y0, cz + s0 * r}, {cx + c1 * r, y0, cz + s1 * r},
                                   {cx + c1 * r, y1, cz + s1 * r}, {cx + c0 * r, y1, cz + s0 * r}};
            const XMFLOAT3 n[4] = {{c0, 0, s0}, {c1, 0, s1}, {c1, 0, s1}, {c0, 0, s0}};
            for (int k = 0; k < 4; ++k) {
                PropVertex v{};
                v.position = p[k];
                v.normal = n[k];
                v.color = col;
                v.extra = XMFLOAT2(0.85f, 0.0f);
                verts.push_back(v);
            }
            indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            if (capTop)  PushTri(p[3], p[2], XMFLOAT3(cx, y1, cz), col);
            if (capBottom) PushTri(p[1], p[0], XMFLOAT3(cx, y0, cz), col);
        }
    }

    // Y 轴球（逐顶点平滑法线，stacks×slices×2 tri）
    void AddSphere(float cx, float cy, float cz, float r, int stacks, int slices, XMFLOAT4 col) {
        for (int i = 0; i < stacks; ++i) {
            const float t0 = 3.14159265f * static_cast<float>(i) / stacks - 1.5707963f;
            const float t1 = 3.14159265f * static_cast<float>(i + 1) / stacks - 1.5707963f;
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
                    v.extra = XMFLOAT2(0.85f, 0.0f);
                    verts.push_back(v);
                }
                indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            }
        }
    }

    // Y 轴圆锥（侧面 + 底盖可选）
    void AddConeY(float cx, float cy, float cz, float r, float h, int sides, XMFLOAT4 col, bool capBottom) {
        const float y0 = cy - h * 0.5f, y1 = cy + h * 0.5f;
        for (int i = 0; i < sides; ++i) {
            const float a0 = 6.2831853f * static_cast<float>(i) / sides;
            const float a1 = 6.2831853f * static_cast<float>(i + 1) / sides;
            const float c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
            // 侧面平面法线（近似取两角中点的径向 + 斜率）
            const float am = 0.5f * (a0 + a1);
            const float slope = r / h;
            const float inv = 1.0f / std::sqrt(1.0f + slope * slope);
            const XMFLOAT3 n(std::cos(am) * inv, slope * inv, std::sin(am) * inv);
            const uint32_t base = static_cast<uint32_t>(verts.size());
            const XMFLOAT3 p[3] = {{cx + c0 * r, y0, cz + s0 * r}, {cx + c1 * r, y0, cz + s1 * r},
                                   {cx, y1, cz}};
            for (int k = 0; k < 3; ++k) {
                PropVertex v{};
                v.position = p[k];
                v.normal = n;
                v.color = col;
                v.extra = XMFLOAT2(0.85f, 0.0f);
                verts.push_back(v);
            }
            indices.insert(indices.end(), {base, base + 1, base + 2});
            if (capBottom) PushTri(p[1], p[0], XMFLOAT3(cx, y0, cz), col);
        }
    }
};

}  // namespace

bool Props::AppendHeroMesh() {
    // Q 版主角：大头 + 圆柱身 + 草帽，面向本地 +Z（眼睛在 +Z 侧）。
    // 实例 scale≈1.2 → 总高 ~1.6 m（契约 kPlayerHeight）。顶点色 albedo，color.a=0 → Ramp Cel 行。
    HeroBuilder b;
    const XMFLOAT4 skin  = {0.96f, 0.80f, 0.66f, 0.0f};
    const XMFLOAT4 shirt = {0.30f, 0.58f, 0.72f, 0.0f};
    const XMFLOAT4 pants = {0.42f, 0.36f, 0.32f, 0.0f};
    const XMFLOAT4 boots = {0.25f, 0.20f, 0.18f, 0.0f};
    const XMFLOAT4 hat   = {0.87f, 0.71f, 0.44f, 0.0f};
    const XMFLOAT4 eyes  = {0.16f, 0.14f, 0.13f, 0.0f};

    // 腿（裤）+ 靴
    b.AddCylinderY(-0.09f, 0.19f, 0.0f, 0.065f, 0.28f, 8, pants, true, false);
    b.AddCylinderY( 0.09f, 0.19f, 0.0f, 0.065f, 0.28f, 8, pants, true, false);
    b.AddBox(-0.09f, 0.05f, 0.03f, 0.075f, 0.05f, 0.11f, boots);
    b.AddBox( 0.09f, 0.05f, 0.03f, 0.075f, 0.05f, 0.11f, boots);
    // 身体（上衣）
    b.AddCylinderY(0.0f, 0.60f, 0.0f, 0.17f, 0.44f, 10, shirt, true, true);
    // 手臂（袖）+ 手（肤色盒）
    b.AddCylinderY(-0.225f, 0.60f, 0.0f, 0.05f, 0.36f, 6, shirt, false, false);
    b.AddCylinderY( 0.225f, 0.60f, 0.0f, 0.05f, 0.36f, 6, shirt, false, false);
    b.AddBox(-0.225f, 0.41f, 0.0f, 0.05f, 0.05f, 0.05f, skin);
    b.AddBox( 0.225f, 0.41f, 0.0f, 0.05f, 0.05f, 0.05f, skin);
    // 头（肤色球，平滑法线）
    b.AddSphere(0.0f, 1.02f, 0.0f, 0.21f, 4, 8, skin);
    // 草帽（锥顶 + 帽檐环）
    b.AddConeY(0.0f, 1.26f, 0.0f, 0.19f, 0.10f, 10, hat, false);
    b.AddCylinderY(0.0f, 1.20f, 0.0f, 0.33f, 0.02f, 10, hat, true, true);
    // 眼睛（+Z 面两小块）
    b.AddBox(-0.075f, 1.05f, 0.195f, 0.028f, 0.04f, 0.012f, eyes);
    b.AddBox( 0.075f, 1.05f, 0.195f, 0.028f, 0.04f, 0.012f, eyes);

    MeshData m{};
    m.info.name = "hero";
    m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
    m.info.bboxMin = XMFLOAT3(-0.34f, 0.0f, -0.12f);
    m.info.bboxMax = XMFLOAT3( 0.34f, 1.34f,  0.12f);
    m.info.outlineUsed = true;
    m.verts = std::move(b.verts);
    m.indices = std::move(b.indices);

    // 单个动态实例：初始藏在地下且 scale=0（Renderer 每帧用 PlayerPose 覆写）
    PropInstance inst{};
    inst.position = XMFLOAT3(0.0f, -100.0f, 0.0f);
    inst.scale = 0.0f;
    inst.outline = 0.5f;
    m.instances.push_back(inst);
    m.info.instanceCount = 1;

    m_meshes.push_back(std::move(m));
    LogInfo("hero 网格就绪：Q 版主角 %u 三角（程序化，B-03 离线烘焙后替换）",
            m_meshes.back().info.triangleCount);
    return true;
}

// P1 V-08：交互物程序化网格（与 hero 同法：平面着色低模 + 顶点色 + Cel 行号 0）
bool Props::AppendInteractableMeshes() {
    // ── rock_block：可击碎岩石（粗块状巨石，约 1.3 m 高；实例 scale 1.5 → ~2 m） ──
    {
        HeroBuilder b;
        const XMFLOAT4 rock  = {0.52f, 0.50f, 0.47f, 0.0f};
        const XMFLOAT4 rockL = {0.62f, 0.60f, 0.56f, 0.0f};
        const XMFLOAT4 rockD = {0.40f, 0.38f, 0.37f, 0.0f};
        b.AddBox(0.0f, 0.50f, 0.0f, 0.58f, 0.50f, 0.52f, rock);
        b.AddCylinderY(0.0f, 0.28f, 0.0f, 0.66f, 0.55f, 7, rockD, true, false);
        b.AddBox(-0.18f, 0.88f, 0.10f, 0.36f, 0.28f, 0.34f, rockL);
        b.AddBox(0.30f, 0.78f, -0.14f, 0.24f, 0.30f, 0.28f, rockL);
        b.AddBox(-0.34f, 0.66f, -0.18f, 0.22f, 0.26f, 0.24f, rock);

        MeshData m{};
        m.info.name = "rock_block";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-0.66f, 0.0f, -0.52f);
        m.info.bboxMax = XMFLOAT3(0.66f, 1.16f, 0.52f);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    // ── stone_block：可推动石块（方整石墩，约 1.0 m；实例 scale 1.25 → ~1.25 m 高） ──
    {
        HeroBuilder b;
        const XMFLOAT4 stone  = {0.66f, 0.64f, 0.60f, 0.0f};
        const XMFLOAT4 stoneD = {0.50f, 0.48f, 0.46f, 0.0f};
        const XMFLOAT4 stoneL = {0.76f, 0.74f, 0.68f, 0.0f};
        b.AddBox(0.0f, 0.42f, 0.0f, 0.44f, 0.42f, 0.44f, stone);
        b.AddBox(0.0f, 0.86f, 0.0f, 0.36f, 0.06f, 0.36f, stoneL);
        b.AddBox(0.0f, 0.05f, 0.0f, 0.48f, 0.06f, 0.48f, stoneD);
        // 侧面刻线（略凸的窄条，给一点手工感）
        b.AddBox(0.45f, 0.42f, 0.0f, 0.02f, 0.30f, 0.06f, stoneD);

        MeshData m{};
        m.info.name = "stone_block";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-0.48f, 0.0f, -0.48f);
        m.info.bboxMax = XMFLOAT3(0.48f, 0.92f, 0.48f);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    // ── lantern_glow：石灯点燃后的暖黄发光罩（extra.y = 自发光 1.0；初始 scale 0 隐藏） ──
    //   造型按 stone_lantern 模型的灯室（六边形纸窗：半径 0.2、y 1.12..1.46，见 props.siprop）外扩一圈，
    //   与灯体同坐标同缩放（1.45）：未点火时隐藏，点灯后正好套在灯室纸窗外侧 → 六扇窗整体发亮。
    {
        HeroBuilder b;
        const XMFLOAT4 glow = {1.7f, 1.05f, 0.40f, 0.0f};   // HDR 暖橙：叠加自发光后过 bloom 阈值，夜里/树荫下也能看出"亮了"
        constexpr float kR = 0.218f;          // 比纸窗半径 0.2 略大 1.8 cm，避免与窗面 z-fighting
        constexpr float kY0 = 1.095f, kY1 = 1.485f;
        constexpr float kPi = 3.14159265f;
        for (int i = 0; i < 6; ++i) {
            const float a0 = kPi / 6.0f + (2.0f * kPi / 6.0f) * static_cast<float>(i);
            const float a1 = kPi / 6.0f + (2.0f * kPi / 6.0f) * static_cast<float>(i + 1);
            const float c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
            b.PushQuad(XMFLOAT3(c0 * kR, kY0, s0 * kR), XMFLOAT3(c1 * kR, kY0, s1 * kR),
                       XMFLOAT3(c1 * kR, kY1, s1 * kR), XMFLOAT3(c0 * kR, kY1, s0 * kR), glow);
        }
        for (PropVertex& v : b.verts) v.extra = XMFLOAT2(0.5f, 1.0f);

        MeshData m{};
        m.info.name = "lantern_glow";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-kR, kY0, -kR);
        m.info.bboxMax = XMFLOAT3(kR, kY1, kR);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    // ── save_lantern：存档石灯（批次4）——比参道路灯（stone_lantern ×0.8）更大更精美：
    //   双层八角基座 + 束腰立柱（双环箍）+ 六角中台 + 六角大灯室（纸窗 + 六根角柱）+
    //   朱红饰带 + 三层反翘屋檐 + 金宝珠顶刹 + 六角檐下金铃。实例 scale 1.0（本地尺寸即世界米，总高 ~3.86 m）。
    {
        HeroBuilder b;
        const XMFLOAT4 stoneL = {0.79f, 0.77f, 0.71f, 0.0f};
        const XMFLOAT4 stone  = {0.66f, 0.65f, 0.60f, 0.0f};
        const XMFLOAT4 stoneD = {0.47f, 0.46f, 0.43f, 0.0f};
        const XMFLOAT4 paper  = {0.92f, 0.80f, 0.54f, 0.0f};   // 纸窗（未点亮时也略暖）
        const XMFLOAT4 vermil = {0.60f, 0.24f, 0.16f, 0.0f};   // 朱红饰带 / 檐下
        const XMFLOAT4 gold   = {0.87f, 0.69f, 0.30f, 0.0f};   // 宝珠 / 金铃
        const float kPi = 3.14159265f;

        // 基座：八角双层（下大上小）+ 十二角莲瓣环
        b.AddCylinderY(0.0f, 0.10f, 0.0f, 0.66f, 0.20f, 8, stoneD, true, false);
        b.AddCylinderY(0.0f, 0.27f, 0.0f, 0.50f, 0.14f, 8, stone, true, true);
        b.AddCylinderY(0.0f, 0.40f, 0.0f, 0.42f, 0.12f, 12, stoneL, true, false);
        // 束腰立柱 + 双环箍
        b.AddCylinderY(0.0f, 0.86f, 0.0f, 0.20f, 0.80f, 8, stone, false, false);
        b.AddCylinderY(0.0f, 0.70f, 0.0f, 0.235f, 0.06f, 8, stoneL, true, true);
        b.AddCylinderY(0.0f, 1.43f, 0.0f, 0.16f, 0.34f, 8, stone, false, false);
        // 六角中台 + 灯室底梁
        b.AddCylinderY(0.0f, 1.68f, 0.0f, 0.46f, 0.16f, 6, stoneL, true, true);
        b.AddCylinderY(0.0f, 1.80f, 0.0f, 0.40f, 0.08f, 6, stoneD, true, true);
        // 灯室：六扇纸窗（r=0.30，y 1.84..2.74）+ 六根角柱
        constexpr float kWinR = 0.30f;
        constexpr float kWinY0 = 1.84f, kWinY1 = 2.74f;
        for (int i = 0; i < 6; ++i) {
            const float a0 = kPi / 6.0f + (2.0f * kPi / 6.0f) * static_cast<float>(i);
            const float a1 = kPi / 6.0f + (2.0f * kPi / 6.0f) * static_cast<float>(i + 1);
            const float c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
            b.PushQuad(XMFLOAT3(c0 * kWinR, kWinY0, s0 * kWinR), XMFLOAT3(c1 * kWinR, kWinY0, s1 * kWinR),
                       XMFLOAT3(c1 * kWinR, kWinY1, s1 * kWinR), XMFLOAT3(c0 * kWinR, kWinY1, s0 * kWinR), paper);
            b.AddBox(c0 * 0.325f, 0.5f * (kWinY0 + kWinY1), s0 * 0.325f, 0.042f, 0.5f * (kWinY1 - kWinY0) + 0.04f,
                     0.042f, stoneD);
        }
        // 灯室顶梁 + 朱红饰带
        b.AddCylinderY(0.0f, 2.79f, 0.0f, 0.44f, 0.10f, 6, stoneL, true, true);
        b.AddCylinderY(0.0f, 2.87f, 0.0f, 0.40f, 0.07f, 6, vermil, false, false);
        // 三层反翘屋檐（由宽到窄的六角檐盘）+ 檐下金铃 ×6
        b.AddCylinderY(0.0f, 2.94f, 0.0f, 0.86f, 0.08f, 6, stoneD, true, true);
        b.AddCylinderY(0.0f, 3.04f, 0.0f, 0.68f, 0.13f, 6, stone, true, true);
        b.AddCylinderY(0.0f, 3.17f, 0.0f, 0.50f, 0.13f, 6, stoneD, true, true);
        for (int i = 0; i < 6; ++i) {
            const float a = kPi / 6.0f + (2.0f * kPi / 6.0f) * static_cast<float>(i);
            b.AddBox(std::cos(a) * 0.72f, 2.80f, std::sin(a) * 0.72f, 0.035f, 0.10f, 0.035f, gold);
        }
        // 顶盖 + 宝珠顶刹
        b.AddConeY(0.0f, 3.34f, 0.0f, 0.36f, 0.22f, 6, stoneD, true);
        b.AddCylinderY(0.0f, 3.49f, 0.0f, 0.055f, 0.10f, 8, gold, false, false);
        b.AddSphere(0.0f, 3.60f, 0.0f, 0.095f, 4, 8, gold);
        b.AddConeY(0.0f, 3.73f, 0.0f, 0.05f, 0.14f, 6, gold, false);

        MeshData m{};
        m.info.name = "save_lantern";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-0.86f, 0.0f, -0.86f);
        m.info.bboxMax = XMFLOAT3(0.86f, 3.86f, 0.86f);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    // ── save_lantern_glow：存档石灯点燃后的暖橙发光罩（套在 save_lantern 灯室纸窗外侧，同坐标系同缩放）──
    {
        HeroBuilder b;
        const XMFLOAT4 glow = {1.7f, 1.05f, 0.40f, 0.0f};
        constexpr float kR = 0.312f;   // 比纸窗半径 0.30 略大 1.2 cm，避免 z-fighting
        constexpr float kY0 = 1.85f, kY1 = 2.73f;
        constexpr float kPi = 3.14159265f;
        for (int i = 0; i < 6; ++i) {
            const float a0 = kPi / 6.0f + (2.0f * kPi / 6.0f) * static_cast<float>(i);
            const float a1 = kPi / 6.0f + (2.0f * kPi / 6.0f) * static_cast<float>(i + 1);
            const float c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
            b.PushQuad(XMFLOAT3(c0 * kR, kY0, s0 * kR), XMFLOAT3(c1 * kR, kY0, s1 * kR),
                       XMFLOAT3(c1 * kR, kY1, s1 * kR), XMFLOAT3(c0 * kR, kY1, s0 * kR), glow);
        }
        for (PropVertex& v : b.verts) v.extra = XMFLOAT2(0.5f, 1.0f);

        MeshData m{};
        m.info.name = "save_lantern_glow";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-kR, kY0, -kR);
        m.info.bboxMax = XMFLOAT3(kR, kY1, kR);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    LogInfo("交互物网格就绪：rock_block / stone_block / lantern_glow / save_lantern / save_lantern_glow（程序化，P1 V-08 + 批次4）");
    return true;
}

// 批次2/7：跳跃平台/神导光柱程序化网格（与 hero 同法：平面着色低模 + 顶点色 + Cel 行号 0）
bool Props::AppendJumpMeshes() {
    // ── jump_step：试炼石阶（批次7 升级视觉：埋入地基 + 墩身腰线 + 顶板檐口 + 四角压石 + 苔痕；
    //     脚印 2.4×2.4 m、顶面局部 +0.90 m、地基下探到 −0.90 m 任 rise 0.5~1.0 都埋实不悬空；
    //     实例落点 = topY − 0.90·scale）──
    {
        HeroBuilder b;
        const XMFLOAT4 stone  = {0.62f, 0.61f, 0.57f, 0.0f};
        const XMFLOAT4 stoneL = {0.74f, 0.73f, 0.68f, 0.0f};
        const XMFLOAT4 stoneD = {0.45f, 0.44f, 0.41f, 0.0f};
        const XMFLOAT4 moss   = {0.38f, 0.47f, 0.29f, 0.0f};
        b.AddBox(0.0f, -0.45f, 0.0f, 1.04f, 0.45f, 1.04f, stoneD);   // 地基 -0.90..0.00（贴坡埋实）
        b.AddBox(0.0f, 0.30f, 0.0f, 0.92f, 0.30f, 0.92f, stone);     // 墩身 0.00..0.60
        b.AddBox(0.0f, 0.60f, 0.0f, 0.99f, 0.035f, 0.99f, stoneD);   // 腰线 0.565..0.635
        b.AddBox(0.0f, 0.795f, 0.0f, 1.10f, 0.105f, 1.10f, stoneL);  // 顶板 0.69..0.90（脚印 2.4×2.4）
        // 四角压石（略高出顶面内圈的边框感，仍在 1.10 内）
        for (int ix = 0; ix < 2; ++ix) {
            for (int iz = 0; iz < 2; ++iz) {
                b.AddBox(-0.99f + 1.98f * ix, 0.80f, -0.99f + 1.98f * iz, 0.11f, 0.10f, 0.11f, stoneD);
            }
        }
        // 侧壁雕刻线 + 苔痕（手工石阶质感）
        b.AddBox(0.955f, 0.33f, 0.05f, 0.035f, 0.17f, 0.55f, stoneD);
        b.AddBox(-0.955f, 0.33f, -0.08f, 0.035f, 0.17f, 0.48f, stoneD);
        b.AddBox(0.955f, 0.10f, -0.35f, 0.030f, 0.10f, 0.30f, moss);
        b.AddBox(-0.955f, 0.12f, 0.38f, 0.030f, 0.12f, 0.26f, moss);

        MeshData m{};
        m.info.name = "jump_step";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-1.20f, -0.90f, -1.20f);
        m.info.bboxMax = XMFLOAT3(1.20f, 0.90f, 1.20f);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    // ── bridge_deck：断桥桥面（批次7 升级：桥面板 + 拼缝 + 侧缘压条 + 断口残板 + 四根长桩 + 横撑，
    //     脚印 2.0×2.0 m、顶面局部 +0.10 m、桩底 −1.80 m（跨地裂时像被扯断的栈桥桩）；
    //     实例落点 = topY − 0.10·scale）──
    {
        HeroBuilder b;
        const XMFLOAT4 wood  = {0.58f, 0.42f, 0.26f, 0.0f};
        const XMFLOAT4 woodL = {0.72f, 0.55f, 0.35f, 0.0f};
        const XMFLOAT4 woodD = {0.40f, 0.28f, 0.17f, 0.0f};
        b.AddBox(0.0f, 0.05f, 0.0f, 1.00f, 0.05f, 1.00f, wood);      // 桥面板 0..0.10（脚印 2.0×2.0）
        for (int k = 0; k < 5; ++k) {                                 // 面板拼缝刻线（略凸 6 mm 的暗缝）
            b.AddBox(-0.76f + 0.38f * k, 0.103f, 0.0f, 0.016f, 0.004f, 0.94f, woodD);
        }
        b.AddBox(0.975f, 0.115f, 0.0f, 0.025f, 0.020f, 0.97f, woodL);   // 两侧缘压条（路缘可读）
        b.AddBox(-0.975f, 0.115f, 0.0f, 0.025f, 0.020f, 0.97f, woodL);
        b.AddBox(0.0f, 0.085f, 0.955f, 0.99f, 0.045f, 0.040f, woodD);   // 断口断面（深色断茬）
        b.AddBox(0.0f, 0.085f, -0.955f, 0.99f, 0.045f, 0.040f, woodD);
        for (int ix = 0; ix < 2; ++ix) {                              // 四根支撑桩（−0.10..−1.80）
            for (int iz = 0; iz < 2; ++iz) {
                b.AddBox(-0.82f + 1.64f * ix, -0.95f, -0.82f + 1.64f * iz, 0.095f, 0.85f, 0.095f, woodD);
            }
        }
        b.AddBox(0.0f, -0.13f, 0.0f, 0.84f, 0.05f, 0.76f, woodD);     // 底部横撑（托梁）
        b.AddBox(0.0f, -0.78f, 0.82f, 0.86f, 0.045f, 0.055f, woodD);  // 桩间横梁（上）
        b.AddBox(0.0f, -0.78f, -0.82f, 0.86f, 0.045f, 0.055f, woodD);
        b.AddBox(0.82f, -1.42f, 0.0f, 0.055f, 0.045f, 0.86f, woodD);  // 桩间横梁（下）
        b.AddBox(-0.82f, -1.42f, 0.0f, 0.055f, 0.045f, 0.86f, woodD);

        MeshData m{};
        m.info.name = "bridge_deck";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-1.00f, -1.80f, -1.00f);
        m.info.bboxMax = XMFLOAT3(1.00f, 0.20f, 1.00f);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    // ── lock_seal：物理阻门「封印光栅」（批次7）——12 根金柱围一圈 + 顶部光环，自发光吃 Bloom；
    //    Locked（前置未完成）时显形套在岩石/推块外围，解锁后收起（状态可读：这道门现在不能过）──
    {
        HeroBuilder b;
        const XMFLOAT4 gold = {1.45f, 1.12f, 0.42f, 0.0f};
        const XMFLOAT4 goldD = {1.05f, 0.78f, 0.28f, 0.0f};
        constexpr int kBars = 12;
        constexpr float kR = 1.32f;
        for (int i = 0; i < kBars; ++i) {
            const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(kBars);
            const float px = std::cos(a) * kR;
            const float pz = std::sin(a) * kR;
            b.AddCylinderY(px, 1.00f, pz, 0.045f, 1.70f, 5, i % 2 == 0 ? gold : goldD, true, false);
        }
        // 顶部光环（16 段薄带：外/内/顶三面）
        constexpr int kSeg = 16;
        constexpr float kRo = 1.34f, kRi = 1.26f, kY0 = 1.80f, kY1 = 1.90f;
        for (int i = 0; i < kSeg; ++i) {
            const float a0 = 6.2831853f * static_cast<float>(i) / static_cast<float>(kSeg);
            const float a1 = 6.2831853f * static_cast<float>(i + 1) / static_cast<float>(kSeg);
            const float c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
            b.PushQuad(XMFLOAT3(c0 * kRo, kY0, s0 * kRo), XMFLOAT3(c1 * kRo, kY0, s1 * kRo),
                       XMFLOAT3(c1 * kRo, kY1, s1 * kRo), XMFLOAT3(c0 * kRo, kY1, s0 * kRo), gold);
            b.PushQuad(XMFLOAT3(c1 * kRi, kY0, s1 * kRi), XMFLOAT3(c0 * kRi, kY0, s0 * kRi),
                       XMFLOAT3(c0 * kRi, kY1, s0 * kRi), XMFLOAT3(c1 * kRi, kY1, s1 * kRi), goldD);
            b.PushQuad(XMFLOAT3(c0 * kRi, kY1, s0 * kRi), XMFLOAT3(c1 * kRi, kY1, s1 * kRi),
                       XMFLOAT3(c1 * kRo, kY1, s1 * kRo), XMFLOAT3(c0 * kRo, kY1, s0 * kRo), gold);
        }
        for (PropVertex& v : b.verts) v.extra = XMFLOAT2(0.7f, 0.55f);   // 自发光 0.55：封印金栅在阴影里也看得见

        MeshData m{};
        m.info.name = "lock_seal";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-1.42f, 0.10f, -1.42f);
        m.info.bboxMax = XMFLOAT3(1.42f, 1.95f, 1.42f);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    // ── push_socket：推块「机关凹槽」（批次8）——路面上明显的石框凹位（内口 2.0×2.0 m 刚好容纳石块），
    //   框面嵌金线 + 四角金帽自发光：告诉玩家「把大石推到这儿」；石块入槽即触发参道石门开启 ──
    {
        HeroBuilder b;
        const XMFLOAT4 stone  = {0.64f, 0.62f, 0.56f, 0.0f};
        const XMFLOAT4 stoneD = {0.42f, 0.41f, 0.37f, 0.0f};
        const XMFLOAT4 stoneL = {0.76f, 0.74f, 0.67f, 0.0f};
        const XMFLOAT4 gold   = {1.45f, 1.12f, 0.42f, 0.0f};
        // 凹槽底板（比地面略低，被石框围住）
        b.AddBox(0.0f, 0.03f, 0.0f, 1.00f, 0.05f, 1.00f, stoneD);
        // 四条石框（内口半宽 1.00、框宽 0.45、顶面 +0.24）
        b.AddBox(0.0f, 0.10f, 1.225f, 1.45f, 0.14f, 0.225f, stone);
        b.AddBox(0.0f, 0.10f, -1.225f, 1.45f, 0.14f, 0.225f, stone);
        b.AddBox(1.225f, 0.10f, 0.0f, 0.225f, 0.14f, 1.00f, stone);
        b.AddBox(-1.225f, 0.10f, 0.0f, 0.225f, 0.14f, 1.00f, stone);
        // 框顶压边（略亮，强调方口轮廓）
        b.AddBox(0.0f, 0.25f, 1.225f, 1.40f, 0.025f, 0.19f, stoneL);
        b.AddBox(0.0f, 0.25f, -1.225f, 1.40f, 0.025f, 0.19f, stoneL);
        b.AddBox(1.225f, 0.25f, 0.0f, 0.19f, 0.025f, 0.86f, stoneL);
        b.AddBox(-1.225f, 0.25f, 0.0f, 0.19f, 0.025f, 0.86f, stoneL);
        // 内口金线（自发光：路面上远远能看到一圈金框）
        b.AddBox(0.0f, 0.28f, 1.04f, 0.92f, 0.015f, 0.035f, gold);
        b.AddBox(0.0f, 0.28f, -1.04f, 0.92f, 0.015f, 0.035f, gold);
        b.AddBox(1.04f, 0.28f, 0.0f, 0.035f, 0.015f, 0.92f, gold);
        b.AddBox(-1.04f, 0.28f, 0.0f, 0.035f, 0.015f, 0.92f, gold);
        // 四角石墩 + 金帽
        for (int ix = 0; ix < 2; ++ix) {
            for (int iz = 0; iz < 2; ++iz) {
                const float sx = ix == 0 ? -1.38f : 1.38f;
                const float sz = iz == 0 ? -1.38f : 1.38f;
                b.AddBox(sx, 0.34f, sz, 0.15f, 0.34f, 0.15f, stone);
                b.AddBox(sx, 0.72f, sz, 0.17f, 0.045f, 0.17f, gold);
            }
        }
        for (PropVertex& v : b.verts) {
            // 只有金色件发光（R 通道 >1.2 的顶点色只有金饰件，石材/木材都不发光）
            if (v.color.x > 1.2f) v.extra = XMFLOAT2(0.7f, 0.55f);
        }

        MeshData m{};
        m.info.name = "push_socket";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-1.55f, -0.10f, -1.55f);
        m.info.bboxMax = XMFLOAT3(1.55f, 0.78f, 1.55f);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    // ── gate_barrier：推块机关门「参道石门」（批次8）——两根石柱 + 双层横梁 + 双扇石板门 + 门环 +
    //   封印金符；横挡主线（宽 6.4 m 模板，实例按门宽缩放）；解锁前碰撞挡路，解锁后整体沉入地下让出通道。
    //   局部：X 沿门宽、Z 为厚度、柱脚埋到 y=-0.60（贴坡不悬空）、门顶 y≈2.90 ──
    {
        HeroBuilder b;
        const XMFLOAT4 stone  = {0.58f, 0.57f, 0.53f, 0.0f};
        const XMFLOAT4 stoneL = {0.72f, 0.70f, 0.64f, 0.0f};
        const XMFLOAT4 stoneD = {0.38f, 0.37f, 0.34f, 0.0f};
        const XMFLOAT4 wood   = {0.42f, 0.29f, 0.19f, 0.0f};
        const XMFLOAT4 woodD  = {0.30f, 0.20f, 0.13f, 0.0f};
        const XMFLOAT4 iron   = {0.28f, 0.27f, 0.26f, 0.0f};
        const XMFLOAT4 gold   = {1.45f, 1.12f, 0.42f, 0.0f};
        // 两根石柱（含柱础/柱头，埋深 0.60）
        for (int side = -1; side <= 1; side += 2) {
            const float px = 3.02f * static_cast<float>(side);
            b.AddBox(px, 1.10f, 0.0f, 0.30f, 1.75f, 0.32f, stone);      // 柱身 -0.65..2.85
            b.AddBox(px, 0.06f, 0.0f, 0.40f, 0.34f, 0.42f, stoneD);     // 柱础 -0.28..0.40（贴坡）
            b.AddBox(px, 2.74f, 0.0f, 0.38f, 0.12f, 0.40f, stoneL);     // 柱头 2.62..2.86
            b.AddBox(px, 2.93f, 0.0f, 0.16f, 0.07f, 0.16f, stoneD);     // 柱顶小石
        }
        // 双层横梁（上层石梁、下层木枋，略出挑）
        b.AddBox(0.0f, 2.55f, 0.0f, 3.38f, 0.16f, 0.27f, stone);
        b.AddBox(0.0f, 2.55f, 0.0f, 3.46f, 0.055f, 0.295f, stoneL);
        b.AddBox(0.0f, 2.30f, 0.0f, 3.18f, 0.085f, 0.21f, wood);
        // 双扇石板门（缝 0.07 m；门高 0.42..2.22）
        for (int side = -1; side <= 1; side += 2) {
            const float cx = 0.71f * static_cast<float>(side);
            b.AddBox(cx, 1.32f, 0.0f, 0.64f, 0.90f, 0.115f, stone);
            // 门面铁箍（上下两道）与边框
            b.AddBox(cx, 0.62f, 0.125f, 0.64f, 0.055f, 0.025f, iron);
            b.AddBox(cx, 2.02f, 0.125f, 0.64f, 0.055f, 0.025f, iron);
            b.AddBox(cx, 1.32f, 0.125f, 0.035f, 0.90f, 0.025f, stoneD);
            // 门环（金，自发光件）
            b.AddBox(0.26f * static_cast<float>(side), 1.34f, 0.145f, 0.065f, 0.065f, 0.03f, gold);
        }
        // 门缝压条 + 石门槛
        b.AddBox(0.0f, 1.32f, 0.0f, 0.04f, 0.90f, 0.13f, stoneD);
        b.AddBox(0.0f, 0.34f, 0.0f, 1.42f, 0.09f, 0.26f, stoneD);
        // 封印金符（挂在横梁中段正反两面，自发光）
        b.AddBox(0.0f, 2.46f, 0.29f, 0.42f, 0.14f, 0.02f, gold);
        b.AddBox(0.0f, 2.46f, -0.29f, 0.42f, 0.14f, 0.02f, gold);
        for (PropVertex& v : b.verts) {
            if (v.color.x > 1.2f) v.extra = XMFLOAT2(0.7f, 0.55f);
        }

        MeshData m{};
        m.info.name = "gate_barrier";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-3.50f, -0.70f, -0.45f);
        m.info.bboxMax = XMFLOAT3(3.50f, 3.02f, 0.45f);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    // ── fence_barrier：木栅栏石障替身（批次29）——支线防漏石障专用：四立柱 + 两道横档 + 竖木板 + 桩帽，
    //   横挡支线↔主线捷径（宽 6.4 m 模板，按门宽缩放）；解锁后与原机关门一样沉入地下（Miyagi 木色不发光）──
    {
        HeroBuilder b;
        const XMFLOAT4 wood  = {0.44f, 0.30f, 0.19f, 0.0f};
        const XMFLOAT4 woodL = {0.56f, 0.40f, 0.26f, 0.0f};
        const XMFLOAT4 woodD = {0.30f, 0.20f, 0.12f, 0.0f};
        // 四根立柱（埋深 0.75，柱帽到 2.40）
        const float postX[4] = {-3.05f, -1.02f, 1.02f, 3.05f};
        for (int k = 0; k < 4; ++k) {
            b.AddBox(postX[k], 0.80f, 0.0f, 0.14f, 1.55f, 0.16f, woodD);
            b.AddBox(postX[k], 2.30f, 0.0f, 0.18f, 0.09f, 0.20f, woodL);
        }
        // 两道横档（正反两面，略突出）
        for (int side = -1; side <= 1; side += 2) {
            const float zz = 0.12f * static_cast<float>(side);
            b.AddBox(0.0f, 0.72f, zz, 3.15f, 0.085f, 0.045f, wood);
            b.AddBox(0.0f, 1.82f, zz, 3.15f, 0.085f, 0.045f, wood);
        }
        // 竖木板（板间留缝）+ 尖头板顶
        for (float x = -2.95f; x <= 2.96f; x += 0.42f) {
            const bool postNear = (std::fabs(x + 3.05f) < 0.18f || std::fabs(x + 1.02f) < 0.18f ||
                                   std::fabs(x - 1.02f) < 0.18f || std::fabs(x - 3.05f) < 0.18f);
            if (postNear) continue;
            b.AddBox(x, 1.34f, -0.10f, 0.065f, 0.92f, 0.035f, wood);
            b.AddBox(x, 2.30f, -0.10f, 0.045f, 0.07f, 0.030f, woodL);
        }
        MeshData m{};
        m.info.name = "fence_barrier";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-3.40f, -0.80f, -0.30f);
        m.info.bboxMax = XMFLOAT3(3.40f, 2.45f, 0.30f);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    // ── pavilion：四岬观景中式凉亭（批次30）——石台基座 8×8 m、台面高 2.4 m、四根朱红立柱、
    //   回字栏杆（正面楼梯口留空）、双层飞檐攒尖顶 + 金顶珠、正面匾额、正前方 8 级石阶（沿局部 +z 下行）；
    //   模板局部 y=0 为地面，台面顶 y=2.4，楼梯从 z=4.0 延伸到 z=7.6；可行走范围由 WorldRuntime QuerySurface 提供 ──
    {
        HeroBuilder b;
        const XMFLOAT4 stone  = {0.66f, 0.63f, 0.57f, 0.0f};
        const XMFLOAT4 stoneL = {0.78f, 0.75f, 0.68f, 0.0f};
        const XMFLOAT4 stoneD = {0.42f, 0.40f, 0.36f, 0.0f};
        const XMFLOAT4 red    = {0.60f, 0.14f, 0.11f, 0.0f};
        const XMFLOAT4 redD   = {0.42f, 0.10f, 0.08f, 0.0f};
        const XMFLOAT4 roof   = {0.20f, 0.25f, 0.33f, 0.0f};
        const XMFLOAT4 roofL  = {0.27f, 0.33f, 0.43f, 0.0f};
        const XMFLOAT4 gold   = {1.10f, 0.86f, 0.36f, 0.0f};
        // 台基 + 台面（台面顶 2.40）——基座向下深埋至 -2.0 m 并加宽石裙边，遮住压台后坡缘交接
        b.AddBox(0.0f, 0.20f, 0.0f, 4.15f, 2.20f, 4.15f, stoneD);
        b.AddBox(0.0f, 0.28f, 0.0f, 4.38f, 0.32f, 4.38f, stone);
        b.AddBox(0.0f, 2.15f, 0.0f, 4.00f, 0.25f, 4.00f, stone);
        b.AddBox(0.0f, 2.38f, 0.0f, 3.86f, 0.03f, 3.86f, stoneL);
        // 四根朱红立柱 + 石柱础（台面 2.40 到檐下 7.00）
        for (int ix = -1; ix <= 1; ix += 2) {
            for (int iz = -1; iz <= 1; iz += 2) {
                const float cx = 3.10f * static_cast<float>(ix);
                const float cz = 3.10f * static_cast<float>(iz);
                b.AddBox(cx, 2.55f, cz, 0.32f, 0.14f, 0.32f, stone);
                b.AddBox(cx, 4.70f, cz, 0.22f, 2.30f, 0.22f, red);
                b.AddBox(cx, 7.00f, cz, 0.28f, 0.14f, 0.28f, redD);
            }
        }
        // 额枋（四边）+ 上枋
        for (int side = -1; side <= 1; side += 2) {
            const float p = 3.10f * static_cast<float>(side);
            b.AddBox(0.0f, 6.62f, p, 3.32f, 0.18f, 0.16f, redD);
            b.AddBox(p, 6.62f, 0.0f, 0.16f, 0.18f, 3.32f, redD);
            b.AddBox(0.0f, 6.98f, p, 3.42f, 0.10f, 0.22f, gold);
            b.AddBox(p, 6.98f, 0.0f, 0.22f, 0.10f, 3.42f, gold);
        }
        // 台面回字栏杆（背面 + 两侧整段，正面楼梯口 |x|>1.5 两小段）
        auto rail = [&](float cx, float cz, float hx, float hz) {
            b.AddBox(cx, 3.02f, cz, hx, 0.07f, hz, red);
            b.AddBox(cx, 3.62f, cz, hx, 0.06f, hz, redD);
        };
        rail(0.0f, -3.85f, 3.85f, 0.07f);
        rail(-3.85f, 0.0f, 0.07f, 3.85f);
        rail(3.85f, 0.0f, 0.07f, 3.85f);
        rail(-2.75f, 3.85f, 1.10f, 0.07f);
        rail(2.75f, 3.85f, 1.10f, 0.07f);
        for (int ix = -1; ix <= 1; ix += 2) {
            for (int k = -3; k <= 3; ++k) {
                b.AddBox(3.85f * ix, 3.32f, 0.95f * k, 0.09f, 0.62f, 0.09f, redD);
            }
            for (int k = 0; k <= 4; ++k) b.AddBox(0.95f * k * ix, 3.32f, -3.85f, 0.09f, 0.62f, 0.09f, redD);
        }
        // 双层飞檐攒尖顶（下檐 10×10 → 上檐 7×7 → 宝顶）
        b.AddBox(0.0f, 7.30f, 0.0f, 5.00f, 0.20f, 5.00f, roof);
        b.AddBox(0.0f, 7.52f, 0.0f, 4.96f, 0.06f, 4.96f, roofL);
        for (int ix = -1; ix <= 1; ix += 2) {
            for (int iz = -1; iz <= 1; iz += 2) {
                b.AddBox(4.95f * static_cast<float>(ix), 7.42f, 4.95f * static_cast<float>(iz), 0.30f, 0.14f, 0.30f, gold);
            }
        }
        b.AddBox(0.0f, 8.00f, 0.0f, 3.55f, 0.30f, 3.55f, roof);
        b.AddBox(0.0f, 8.36f, 0.0f, 3.30f, 0.12f, 3.30f, roofL);
        b.AddBox(0.0f, 8.72f, 0.0f, 2.10f, 0.26f, 2.10f, roof);
        b.AddBox(0.0f, 9.05f, 0.0f, 1.35f, 0.16f, 1.35f, roofL);
        b.AddBox(0.0f, 9.34f, 0.0f, 0.55f, 0.22f, 0.55f, gold);
        b.AddBox(0.0f, 9.72f, 0.0f, 0.24f, 0.26f, 0.24f, gold);
        // 正面匾额（悬于额枋下）
        b.AddBox(0.0f, 6.05f, 3.34f, 0.95f, 0.34f, 0.05f, gold);
        // 正前方 8 级石阶（z=4.0 → 7.6，逐级降高）
        for (int k = 0; k < 8; ++k) {
            const float zc = 4.0f + 0.225f + 0.45f * static_cast<float>(k);
            const float topY = 2.4f * (1.0f - (static_cast<float>(k) + 0.5f) / 8.0f);
            const float halfH = std::max(0.08f, topY * 0.5f);
            b.AddBox(0.0f, halfH, zc, 1.40f, halfH, 0.225f, (k % 2 == 0) ? stone : stoneL);
        }
        // 台阶两侧护栏石墩
        for (int side = -1; side <= 1; side += 2) {
            b.AddBox(1.52f * static_cast<float>(side), 1.55f, 7.35f, 0.14f, 0.85f, 0.14f, stone);
        }
        for (PropVertex& v : b.verts) {
            if (v.color.x > 1.05f && v.color.y > 0.8f) v.extra = XMFLOAT2(0.45f, 0.35f);
        }
        MeshData m{};
        m.info.name = "pavilion";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-5.2f, -1.0f, -5.2f);
        m.info.bboxMax = XMFLOAT3(5.2f, 10.1f, 7.8f);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    // ── slime：支线蓝色史莱姆（批次32）——低模扁球蓝色果冻体 + 亮蓝高光斑 + 两只深色大眼（含眼白高光），
    //   局部原点在脚下、面向 +Z；整体高 ≈0.95 m、宽 ≈1.4 m；实例由 SyncSlimes 每帧驱动（跳跃/鼓胀/缩没）──
    {
        HeroBuilder b;
        const XMFLOAT4 blueTop  = {0.34f, 0.68f, 1.00f, 0.0f};
        const XMFLOAT4 blueMid  = {0.20f, 0.52f, 0.92f, 0.0f};
        const XMFLOAT4 blueBot  = {0.10f, 0.30f, 0.66f, 0.0f};
        const XMFLOAT4 shine    = {0.62f, 0.85f, 1.00f, 0.0f};
        const XMFLOAT4 eyeDark  = {0.04f, 0.06f, 0.12f, 0.0f};
        const XMFLOAT4 eyeWhite = {0.93f, 0.98f, 1.00f, 0.0f};
        constexpr float kCx = 0.0f, kCy = 0.42f, kCz = 0.0f;
        constexpr float kRx = 0.62f, kRy = 0.46f, kRz = 0.58f;
        constexpr int kStacks = 5, kSlices = 10;
        auto ell = [&](float t, float a) {
            const float nx = std::cos(t) * std::cos(a), ny = std::sin(t), nz = std::cos(t) * std::sin(a);
            return XMFLOAT3(kCx + nx * kRx, kCy + ny * kRy, kCz + nz * kRz);
        };
        for (int i = 0; i < kStacks; ++i) {
            const float t0 = 3.14159265f * static_cast<float>(i) / kStacks - 1.5707963f;
            const float t1 = 3.14159265f * static_cast<float>(i + 1) / kStacks - 1.5707963f;
            const float nyMid = 0.5f * (std::sin(t0) + std::sin(t1));
            const XMFLOAT4 col = nyMid > 0.35f ? blueTop : (nyMid < -0.25f ? blueBot : blueMid);
            for (int j = 0; j < kSlices; ++j) {
                const float a0 = 6.2831853f * static_cast<float>(j) / kSlices;
                const float a1 = 6.2831853f * static_cast<float>(j + 1) / kSlices;
                b.PushQuad(ell(t0, a0), ell(t0, a1), ell(t1, a1), ell(t1, a0), col);
            }
        }
        // 顶部亮蓝高光斑（小半埋在头顶偏前）
        b.AddSphere(0.17f, 0.78f, 0.08f, 0.14f, 3, 6, shine);
        // 大眼（深色） + 眼白高光
        for (int side = -1; side <= 1; side += 2) {
            const float ex = 0.19f * static_cast<float>(side);
            b.AddBox(ex, 0.52f, 0.53f, 0.070f, 0.105f, 0.050f, eyeDark);
            b.AddBox(ex - 0.022f * static_cast<float>(side), 0.565f, 0.575f, 0.026f, 0.032f, 0.022f, eyeWhite);
        }

        MeshData m{};
        m.info.name = "slime";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-0.70f, 0.0f, -0.65f);
        m.info.bboxMax = XMFLOAT3(0.70f, 1.00f, 0.70f);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    // ── slime_pearl：史莱姆掉落的「灵珠」（批次32）——自发光青蓝小球（r0.17，吃 Bloom），
    //   隐藏占位实例由 SyncSlimes 驱动（掉落漂浮/自转/拾取隐藏）──
    {
        HeroBuilder b;
        const XMFLOAT4 cyan = {0.55f, 0.95f, 1.00f, 0.0f};
        b.AddSphere(0.0f, 0.0f, 0.0f, 0.17f, 4, 8, cyan);
        for (PropVertex& v : b.verts) v.extra = XMFLOAT2(0.40f, 1.0f);

        MeshData m{};
        m.info.name = "slime_pearl";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-0.17f, -0.17f, -0.17f);
        m.info.bboxMax = XMFLOAT3(0.17f, 0.17f, 0.17f);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    // ── summit_altar / summit_altar_glow：山顶神祠祈愿装置（批次33）——
    //   三阶石基 + 四角朱柱金顶 + 供台承露盘 + 背后神牌；悬浮灵珠（glow 子网格）在五门完成后显形，
    //   主角按 E 启动后才会触发登顶结算 ──
    {
        HeroBuilder b;
        const XMFLOAT4 stoneL = {0.80f, 0.78f, 0.72f, 0.0f};
        const XMFLOAT4 stone  = {0.68f, 0.66f, 0.61f, 0.0f};
        const XMFLOAT4 stoneD = {0.50f, 0.49f, 0.45f, 0.0f};
        const XMFLOAT4 woodD  = {0.30f, 0.20f, 0.15f, 0.0f};
        const XMFLOAT4 red    = {0.72f, 0.24f, 0.18f, 0.0f};
        const XMFLOAT4 gold   = {1.45f, 1.14f, 0.46f, 0.0f};
        b.AddBox(0.0f, 0.10f, 0.0f, 0.82f, 0.10f, 0.82f, stoneD);
        b.AddBox(0.0f, 0.27f, 0.0f, 0.62f, 0.07f, 0.62f, stone);
        b.AddBox(0.0f, 0.41f, 0.0f, 0.46f, 0.07f, 0.46f, stoneL);
        for (int sx = -1; sx <= 1; sx += 2) {
            for (int sz = -1; sz <= 1; sz += 2) {
                b.AddBox(0.58f * static_cast<float>(sx), 0.68f, 0.58f * static_cast<float>(sz), 0.05f, 0.40f, 0.05f, red);
                b.AddBox(0.58f * static_cast<float>(sx), 1.02f, 0.58f * static_cast<float>(sz), 0.075f, 0.045f, 0.075f, gold);
            }
        }
        b.AddBox(0.0f, 0.72f, 0.0f, 0.16f, 0.24f, 0.16f, woodD);
        b.AddBox(0.0f, 0.99f, 0.0f, 0.36f, 0.045f, 0.36f, stoneD);
        b.AddBox(0.0f, 1.045f, 0.0f, 0.30f, 0.025f, 0.30f, gold);
        b.AddBox(0.0f, 1.26f, -0.32f, 0.20f, 0.42f, 0.035f, stone);
        b.AddBox(0.0f, 0.84f, -0.32f, 0.24f, 0.05f, 0.06f, gold);
        b.AddBox(0.0f, 1.70f, -0.32f, 0.24f, 0.05f, 0.06f, gold);

        MeshData m{};
        m.info.name = "summit_altar";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-0.95f, 0.0f, -0.95f);
        m.info.bboxMax = XMFLOAT3(0.95f, 1.85f, 0.95f);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    {
        HeroBuilder b;
        const XMFLOAT4 orb = {0.62f, 1.02f, 1.22f, 0.0f};
        b.AddSphere(0.0f, 1.42f, 0.0f, 0.19f, 5, 9, orb);
        for (int k = 0; k < 6; ++k) {
            const float a = 6.2831853f * static_cast<float>(k) / 6.0f;
            b.AddSphere(std::cos(a) * 0.33f, 1.42f, std::sin(a) * 0.33f, 0.05f, 3, 6, orb);
        }
        for (PropVertex& v : b.verts) v.extra = XMFLOAT2(0.40f, 1.0f);

        MeshData m{};
        m.info.name = "summit_altar_glow";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-0.42f, 1.15f, -0.42f);
        m.info.bboxMax = XMFLOAT3(0.42f, 1.72f, 0.42f);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    // ── hero_aura：集齐四灵珠外观奖励「灵珠光环」（批次33）——头顶金色光环 + 环上 4 颗青蓝灵珠，
    //   自发光 HDR 色；动态实例跟随主角（UpdateHeroAura），未解锁 scale=0 隐藏 ──
    {
        HeroBuilder b;
        const XMFLOAT4 goldGlow = {1.85f, 1.50f, 0.58f, 0.0f};
        const XMFLOAT4 cyanGlow = {0.58f, 1.02f, 1.18f, 0.0f};
        constexpr int kSeg = 18;
        constexpr float rIn = 0.34f, rOut = 0.46f, y = 1.78f;
        for (int j = 0; j < kSeg; ++j) {
            const float a0 = 6.2831853f * static_cast<float>(j) / kSeg;
            const float a1 = 6.2831853f * static_cast<float>(j + 1) / kSeg;
            const XMFLOAT3 p0(std::cos(a0) * rIn, y, std::sin(a0) * rIn);
            const XMFLOAT3 p1(std::cos(a0) * rOut, y, std::sin(a0) * rOut);
            const XMFLOAT3 p2(std::cos(a1) * rOut, y, std::sin(a1) * rOut);
            const XMFLOAT3 p3(std::cos(a1) * rIn, y, std::sin(a1) * rIn);
            b.PushQuad(p0, p1, p2, p3, goldGlow);
        }
        for (int k = 0; k < 4; ++k) {
            const float a = 6.2831853f * static_cast<float>(k) / 4.0f;
            b.AddSphere(std::cos(a) * 0.52f, y + 0.04f, std::sin(a) * 0.52f, 0.075f, 3, 6, cyanGlow);
        }
        for (PropVertex& v : b.verts) v.extra = XMFLOAT2(0.40f, 1.0f);

        MeshData m{};
        m.info.name = "hero_aura";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-0.68f, 1.55f, -0.68f);
        m.info.bboxMax = XMFLOAT3(0.68f, 1.95f, 0.68f);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        m_meshes.push_back(std::move(m));
    }
    // ── beacon_beam：神导光柱（Y 圆柱 r0.55 × 高 34 m；顶点色白=占位，运行时按流程阶段重染；
    //     extra.y = 1.0 自发光 → 过 Bloom 阈值；初始 scale 0 隐藏，UpdateBeacon 每帧驱动）──
    {
        HeroBuilder b;
        const XMFLOAT4 white = {1.0f, 1.0f, 1.0f, 0.0f};
        constexpr int kSides = 10;
        constexpr float kR = 0.55f;
        constexpr float kH = 34.0f;
        for (int i = 0; i < kSides; ++i) {
            const float a0 = 6.2831853f * static_cast<float>(i) / kSides;
            const float a1 = 6.2831853f * static_cast<float>(i + 1) / kSides;
            const float c0 = std::cos(a0), s0 = std::sin(a0);
            const float c1 = std::cos(a1), s1 = std::sin(a1);
            b.PushQuad(XMFLOAT3(c0 * kR, 0.0f, s0 * kR), XMFLOAT3(c1 * kR, 0.0f, s1 * kR),
                       XMFLOAT3(c1 * kR, kH, s1 * kR), XMFLOAT3(c0 * kR, kH, s0 * kR), white);
            b.PushTri(XMFLOAT3(c0 * kR, kH, s0 * kR), XMFLOAT3(c1 * kR, kH, s1 * kR),
                      XMFLOAT3(0.0f, kH, 0.0f), white);   // 顶盖
        }
        for (PropVertex& v : b.verts) v.extra = XMFLOAT2(0.5f, 1.0f);

        MeshData m{};
        m.info.name = "beacon_beam";
        m.info.triangleCount = static_cast<uint32_t>(b.indices.size()) / 3;
        m.info.bboxMin = XMFLOAT3(-kR, 0.0f, -kR);
        m.info.bboxMax = XMFLOAT3(kR, kH, kR);
        m.verts = std::move(b.verts);
        m.indices = std::move(b.indices);
        // 单个动态实例：初始藏于地下且 scale=0（Renderer 每帧按流程目标点覆写）
        PropInstance inst{};
        inst.position = XMFLOAT3(0.0f, -100.0f, 0.0f);
        inst.scale = 0.0f;
        m.instances.push_back(inst);
        m.info.instanceCount = 1;
        m_beaconMesh = static_cast<int>(m_meshes.size());
        m_beaconInst = 0;
        m_beaconColorValid = false;
        m_meshes.push_back(std::move(m));
    }
    LogInfo("跳跃平台/光柱/机关/凉亭/史莱姆/神祠装置/外观网格就绪：jump_step / bridge_deck / lock_seal / push_socket / "
            "gate_barrier / fence_barrier / pavilion / slime / slime_pearl / summit_altar / summit_altar_glow / "
            "hero_aura / beacon_beam（程序化）");
    return true;
}

// 批次2：跳跃平台实体化（SetupInteractables 之后调用；topY 已由 BuildIslandCpu 预计算）
void Props::SetupJumpPads(const WorldRuntime& world, const Terrain& terrain) {
    const IslandDesc& d = world.Desc();
    for (const JumpPadDesc& pad : d.jumpPads) {
        const bool deck = (pad.kind == "deck");
        const char* meshName = deck ? "bridge_deck" : "jump_step";
        const int mi = FindMesh(meshName);
        if (mi < 0) continue;
        MeshData& m = m_meshes[static_cast<size_t>(mi)];
        const float meshHalfX = deck ? 1.00f : 1.20f;
        const float meshTop = deck ? 0.10f : 0.90f;   // 网格顶面局部高度
        const float scale = (meshHalfX > 1e-3f) ? pad.halfX / meshHalfX : 1.0f;
        PropInstance inst{};
        inst.position = XMFLOAT3(pad.pos.x, pad.topY - meshTop * scale, pad.pos.z);
        inst.yaw = pad.yaw;
        inst.scale = scale;
        inst.tint = 0.5f;
        inst.outline = 1.0f;
        AddInstance(static_cast<uint32_t>(mi), inst);
        m.info.outlineUsed = true;
        // 底部接触暗斑（跟随脚印外沿，贴合地形）
        BuildContactMesh(terrain, pad.pos.x, pad.pos.z, std::max(pad.halfX, pad.halfZ) * 1.35f, 0.32f);
        LogInfo("跳跃平台实例 %s [%s] mesh=%s scale=%.2f top=%.2f", pad.id.c_str(), pad.kind.c_str(), meshName,
                scale, pad.topY);
    }
    // 批次30：四岬观景凉亭实例（中式凉亭网格，原点贴地形）
    const int pavMesh = FindMesh("pavilion");
    if (pavMesh >= 0) {
        for (const PavilionDesc& pv : d.pavilions) {
            PropInstance inst{};
            inst.position = XMFLOAT3(pv.pos.x, pv.baseY, pv.pos.z);
            inst.yaw = pv.yaw;
            inst.scale = 1.0f;
            inst.tint = 0.5f;
            inst.outline = 1.0f;
            AddInstance(static_cast<uint32_t>(pavMesh), inst);
            m_meshes[pavMesh].info.outlineUsed = true;
            BuildContactMesh(terrain, pv.pos.x, pv.pos.z, 5.4f, 0.34f);
            LogInfo("观景凉亭实例 %s 网格 pavilion yaw=%.2f 台面(y)=%.2f", pv.id.c_str(), pv.yaw, pv.floorY);
        }
    }
}

// 批次8：推块机关门实体化（SetupJumpPads 之后调用；CreateGpu 之前）
void Props::SetupBarriers(const WorldRuntime& world, const Terrain& terrain) {
    m_barrierBindings.clear();
    const IslandDesc& d = world.Desc();
    const int gateMesh = FindMesh("gate_barrier");
    const int fenceMesh = FindMesh("fence_barrier");   // 批次29：支线防漏石障改木栅栏
    const int socketMesh = FindMesh("push_socket");
    std::vector<uint16_t> socketDone;   // 批次28：多个机关门共用同一推块解锁时，凹槽只摆一次（避免重叠闪烁）
    for (size_t i = 0; i < d.barriers.size(); ++i) {
        const BarrierDesc& bd = d.barriers[i];
        // 机关凹槽：摆在解锁推块的槽位（target）上——「把大石推到这里」的视觉靶位
        bool socketAlready = false;
        for (uint16_t idx : socketDone) socketAlready = socketAlready || (idx == bd.unlockIdx);
        if (socketMesh >= 0 && bd.unlockIdxValid && !socketAlready) {
            socketDone.push_back(bd.unlockIdx);
            const InteractableDesc& it = world.Interactables().Desc(bd.unlockIdx);
            if (it.kind == InteractKind::Push && it.hasTarget) {
                const float sh = terrain.HeightAt(it.targetX, it.targetZ);
                PropInstance s{};
                s.position = XMFLOAT3(it.targetX, sh - 0.02f, it.targetZ);
                s.yaw = 0.0f;
                s.scale = 1.0f;
                s.tint = 0.5f;
                s.outline = 1.0f;
                AddInstance(static_cast<uint32_t>(socketMesh), s);
                m_meshes[socketMesh].info.outlineUsed = true;
                LogInfo("推块机关凹槽 push_socket @(%.1f, %.1f) h=%.2f（%s 的槽位）", it.targetX, it.targetZ, sh,
                        it.id.c_str());
            }
        }
        const int useMesh = (bd.sideBlock && fenceMesh >= 0) ? fenceMesh : gateMesh;
        if (useMesh < 0) continue;
        const float dx = bd.b.x - bd.a.x, dz = bd.b.z - bd.a.z;
        const float len = std::sqrt(dx * dx + dz * dz);
        if (len < 1.0f) continue;
        const float ux = dx / len, uz = dz / len;
        // 门底高度取沿门宽 5 点最低地形 - 0.15（贴坡不悬空；柱脚还有 0.6 m 埋深）
        float minH = 1e9f;
        for (int k = 0; k < 5; ++k) {
            const float t = 0.25f * static_cast<float>(k);
            minH = std::min(minH, terrain.HeightAt(bd.a.x + dx * t, bd.a.z + dz * t));
        }
        const float baseY = minH - 0.15f;
        PropInstance inst{};
        inst.position = XMFLOAT3(bd.a.x + dx * 0.5f, baseY, bd.a.z + dz * 0.5f);
        inst.yaw = std::atan2(-uz, ux);   // 局部 +X 对齐门宽方向 (ux, uz)
        inst.scale = len / 6.4f;
        inst.tint = 0.5f;
        inst.outline = 1.0f;
        BarrierBinding bb{};
        bb.descIndex = static_cast<uint16_t>(i);
        bb.mesh = useMesh;
        bb.inst = static_cast<uint32_t>(m_meshes[useMesh].instances.size());
        bb.baseY = baseY;
        bb.sinkDepth = bd.height * inst.scale + 1.3f;   // 沉到门顶低于地面 ≥0.4 m
        bb.openT = world.BarrierOpen(bd) ? 1.0f : 0.0f;
        bb.lastApplied = bb.openT;
        AddInstance(static_cast<uint32_t>(useMesh), inst);
        m_meshes[useMesh].info.outlineUsed = true;
        // 门体落地的接触暗斑（横跨路面：左右各铺一块）
        BuildContactMesh(terrain, bd.a.x + dx * 0.25f, bd.a.z + dz * 0.25f, 1.5f, 0.34f);
        BuildContactMesh(terrain, bd.a.x + dx * 0.75f, bd.a.z + dz * 0.75f, 1.5f, 0.34f);
        m_barrierBindings.push_back(bb);
        LogInfo("机关门实体 %s：宽 %.1f m 高 %.1f m 落点 (%.1f, %.1f) baseY=%.2f sink=%.2f 解锁=%s", bd.id.c_str(),
                len, bd.height, inst.position.x, inst.position.z, baseY, bb.sinkDepth, bd.unlockBy.c_str());
    }
}

bool Props::SyncBarriers(const WorldRuntime& world, float dt, const Terrain& /*terrain*/, Uploader& uploader) {
    if (!m_gpuReady || m_barrierBindings.empty()) return false;
    const IslandDesc& d = world.Desc();
    bool changed = false;
    for (BarrierBinding& bb : m_barrierBindings) {
        if (bb.descIndex >= d.barriers.size() || bb.mesh < 0) continue;
        const bool open = world.BarrierOpen(d.barriers[bb.descIndex]);
        const float target = open ? 1.0f : 0.0f;
        if (std::fabs(bb.openT - target) < 1e-4f && std::fabs(bb.lastApplied - bb.openT) < 1e-4f) continue;
        // 解锁 → 0.9 s 沉入地下；R 场景重置 → 升回原位
        if (open) {
            bb.openT = std::min(1.0f, bb.openT + dt / 0.9f);
        } else {
            bb.openT = std::max(0.0f, bb.openT - dt / 0.9f);
        }
        const float e = bb.openT * bb.openT * (3.0f - 2.0f * bb.openT);
        if (std::fabs(e - bb.lastApplied) < 1e-4f) continue;
        MeshData& m = m_meshes[static_cast<size_t>(bb.mesh)];
        if (bb.inst >= m.instances.size()) continue;
        m.instances[bb.inst].position.y = bb.baseY - bb.sinkDepth * e;
        bb.lastApplied = e;
        changed |= UploadInstances(static_cast<uint32_t>(bb.mesh), uploader);
    }
    return changed;
}

// 批次32：支线蓝色史莱姆 + 灵珠掉落物实体化（SetupBarriers 之后调用；CreateGpu 之前）
void Props::SetupSlimes(const WorldRuntime& world, const Terrain& terrain) {
    const IslandDesc& d = world.Desc();
    m_slimeMesh = FindMesh("slime");
    m_slimePearlMesh = FindMesh("slime_pearl");
    if (m_slimeMesh < 0) return;
    MeshData& sm = m_meshes[static_cast<size_t>(m_slimeMesh)];
    sm.instances.clear();
    sm.info.instanceCount = 0;
    sm.info.outlineUsed = true;
    MeshData* pm = (m_slimePearlMesh >= 0) ? &m_meshes[static_cast<size_t>(m_slimePearlMesh)] : nullptr;
    if (pm) {
        pm->instances.clear();
        pm->info.instanceCount = 0;
    }
    for (const SlimeDesc& sd : d.slimes) {
        const float h = terrain.HeightAt(sd.pos.x, sd.pos.z);
        PropInstance inst{};
        inst.position = XMFLOAT3(sd.pos.x, h, sd.pos.z);
        inst.yaw = 0.0f;
        inst.scale = 0.9f;
        inst.tint = 0.5f;
        inst.outline = 1.0f;
        AddInstance(static_cast<uint32_t>(m_slimeMesh), inst);
        if (pm) {
            PropInstance p{};
            p.position = XMFLOAT3(sd.pos.x, h + 0.62f, sd.pos.z);
            p.scale = 0.0f;
            p.tint = 0.5f;
            p.outline = 0.0f;
            AddInstance(static_cast<uint32_t>(m_slimePearlMesh), p);
        }
    }
    LogInfo("[战斗] 史莱姆实体就绪：%zu 只（网格 slime%s，掉落物 slime_pearl%s）", d.slimes.size(),
            m_slimeMesh >= 0 ? "" : "缺失", m_slimePearlMesh >= 0 ? "" : "缺失");
}

bool Props::SyncSlimes(const SlimeSystem& slimes, const Terrain& terrain, Uploader& uploader) {
    if (!m_gpuReady || m_slimeMesh < 0 || m_slimeMesh >= static_cast<int>(m_meshes.size())) return false;
    MeshData& sm = m_meshes[static_cast<size_t>(m_slimeMesh)];
    const std::vector<SlimeUnit>& units = slimes.Units();
    const std::vector<SlimePearl>& pearls = slimes.Pearls();
    if (sm.instances.size() < units.size()) return false;

    constexpr float kBaseScale = 0.9f;
    for (size_t i = 0; i < units.size(); ++i) {
        const SlimeUnit& u = units[i];
        PropInstance& inst = sm.instances[i];
        const float gh = terrain.HeightAt(u.x, u.z);
        inst.position = XMFLOAT3(u.x, gh + 0.02f, u.z);
        inst.yaw = u.yaw;
        inst.outline = 1.0f;
        if (u.state == SlimeState::Alive) {
            // 果冻弹跳：上下起伏 + 落地压扁/起跳拉长（用统一缩放轻微脉动近似）+ 受击鼓胀
            const float hop = std::max(0.0f, std::sin(u.bobPhase));
            inst.position.y = gh + 0.02f + hop * 0.20f;
            const float squash = 1.0f + 0.07f * std::sin(u.bobPhase * 2.0f) + 0.20f * u.hitFlash;
            inst.scale = kBaseScale * squash;
        } else {
            // 死亡：0.32 s 内缩没隐藏
            const float t = std::min(1.0f, u.deadSeconds / 0.32f);
            inst.scale = kBaseScale * (1.0f - t) * (1.0f - t);
        }
    }
    UploadInstances(static_cast<uint32_t>(m_slimeMesh), uploader);

    if (m_slimePearlMesh >= 0 && m_slimePearlMesh < static_cast<int>(m_meshes.size())) {
        MeshData& pm = m_meshes[static_cast<size_t>(m_slimePearlMesh)];
        if (pm.instances.size() >= pearls.size()) {
            for (size_t i = 0; i < pearls.size(); ++i) {
                const SlimePearl& p = pearls[i];
                PropInstance& inst = pm.instances[i];
                const float gh = terrain.HeightAt(p.x, p.z);
                if (p.active) {
                    const float bob = std::sin(p.age * 3.2f + p.phase) * 0.10f;
                    inst.position = XMFLOAT3(p.x, gh + 0.62f + bob, p.z);
                    inst.yaw = p.age * 2.2f;
                    inst.scale = 1.5f + 0.15f * std::sin(p.age * 6.0f);
                    inst.outline = 0.6f;
                } else {
                    inst.position = XMFLOAT3(p.x, gh + 0.62f, p.z);
                    inst.scale = 0.0f;
                    inst.outline = 0.0f;
                }
            }
            UploadInstances(static_cast<uint32_t>(m_slimePearlMesh), uploader);
        }
    }
    return true;
}

// 批次2：参道灯笼线（[guide] 折线驱动；SetupInteractables 之后调用——glow 实例序号不与交互石灯冲突）
void Props::SetupGuideLanterns(const WorldRuntime& world, const Terrain& terrain) {
    const IslandDesc& d = world.Desc();
    if (d.guide.path.size() < 2) return;
    const int body = FindMesh("stone_lantern");
    const int glow = FindMesh("lantern_glow");
    if (body < 0) return;
    constexpr float kScale = 0.8f;   // 小号（可交互石灯 1.45，尺寸明显区分）

    // 避让：交互物（含可交互石灯）/ 收集物 / 跳跃平台（不挡落点）
    auto tooClose = [&](float x, float z) {
        for (const InteractableDesc& it : d.interactables) {
            if (Dist2D(x, z, it.x, it.z) < 4.0f) return true;
        }
        for (const CollectibleDesc& c : d.collectibles) {
            if (Dist2D(x, z, c.pos.x, c.pos.z) < 2.6f) return true;
        }
        for (const JumpPadDesc& p : d.jumpPads) {
            if (Dist2D(x, z, p.pos.x, p.pos.z) < std::max(p.halfX, p.halfZ) + 2.2f) return true;
        }
        return false;
    };
    // 距任一跳跃平台 12 m 内 = 跳跃段（间距变密 = 跳跃提示）
    auto nearPad = [&](float x, float z) {
        for (const JumpPadDesc& p : d.jumpPads) {
            if (Dist2D(x, z, p.pos.x, p.pos.z) < 12.0f) return true;
        }
        return false;
    };
    // 到参道折线的最短距离（米）——细节处（拐角）也要保证灯不落进路面中央
    auto distToGuide = [&](float x, float z) {
        float best = 1e9f;
        for (size_t i = 0; i + 1 < d.guide.path.size(); ++i) {
            const float ax = d.guide.path[i].x, az = d.guide.path[i].z;
            const float vx = d.guide.path[i + 1].x - ax, vz = d.guide.path[i + 1].z - az;
            const float l2 = vx * vx + vz * vz;
            float u = 0.0f;
            if (l2 > 1e-6f) u = ((x - ax) * vx + (z - az) * vz) / l2;
            u = std::clamp(u, 0.0f, 1.0f);
            const float dx = x - (ax + vx * u), dz = z - (az + vz * u);
            best = std::min(best, std::sqrt(dx * dx + dz * dz));
        }
        return best;
    };

    // 批次3（地形引导）+ 批次4（清爽路面）：路灯退为「稀疏点景」——间距按全环累计弧长算（不因折线顶点重置
    //   而加密），主引导交给地形雕刻出的山腰台地与踩实土路；路灯只摆路肩（中心线外 3.0 m，踏面半宽 ≤2.25 m），
    //   且与折线保持 ≥2.4 m、开头 12 m 出生段不摆、跳跃段附近自动加密作跳跃提示。
    constexpr float kOff = 3.0f;        // 灯到中心线的横向距离（路肩外，绝不落进踏面）
    constexpr float kMinGuideDist = 2.4f;  // 距折线最小距离（拐角处会把灯往外推/跳过）
    int placed = 0;
    float sinceLast = 1e9f;   // 距上一对灯走过的弧长（跨顶点累计）
    float arc = 0.0f;         // 从折线起点累计的弧长
    for (size_t i = 0; i + 1 < d.guide.path.size(); ++i) {
        const float ax = d.guide.path[i].x, az = d.guide.path[i].z;
        const float bx = d.guide.path[i + 1].x, bz = d.guide.path[i + 1].z;
        const float dx = bx - ax, dz = bz - az;
        const float len = std::sqrt(dx * dx + dz * dz);
        if (len < 0.5f) continue;
        const float dirX = dx / len, dirZ = dz / len;
        const float yaw = std::atan2(dirX, dirZ);            // 面向参道前进方向
        const float pxr = -dirZ, pzr = dirX;                 // 垂直方向（成对摆放）
        for (float t = 0.0f; t < len; t += 1.0f) {
            const float px = ax + dirX * t;
            const float pz = az + dirZ * t;
            const float step = nearPad(px, pz) ? d.guide.jumpSpacing : d.guide.spacing;
            if (arc >= 12.0f && sinceLast >= step) {
                for (int side = 0; side < 2; ++side) {
                    const float lx = px + (side ? -pxr : pxr) * kOff;
                    const float lz = pz + (side ? -pzr : pzr) * kOff;
                    const float h = terrain.HeightAt(lx, lz);
                    if (h < 0.35f || tooClose(lx, lz)) continue;              // 不下水、不挡交互
                    if (distToGuide(lx, lz) < kMinGuideDist) continue;        // 不落进路面中央
                    PropInstance inst{};
                    inst.position = XMFLOAT3(lx, h - 0.05f, lz);
                    inst.yaw = yaw;
                    inst.scale = kScale;
                    inst.tint = 0.5f;
                    inst.outline = 0.9f;
                    AddInstance(static_cast<uint32_t>(body), inst);
                    if (glow >= 0) {
                        PropInstance g{};
                        g.position = inst.position;
                        g.yaw = yaw;
                        g.scale = kScale;   // 常亮：参道灯笼一直发光（交互石灯未点燃时隐藏，二者区分）
                        g.outline = 0.0f;
                        AddInstance(static_cast<uint32_t>(glow), g);
                    }
                    BuildContactMesh(terrain, lx, lz, 0.55f, 0.20f);
                    ++placed;
                }
                sinceLast = 0.0f;
            }
            sinceLast += 1.0f;
            arc += 1.0f;
        }
    }
    // 批次24：可选分岔支线石灯笼——沿 [side.NN] 折线每 8 m 一对（比主线 38 m 密 → 岔路口一眼可见、沿路指到观景点）
    for (const SideTrailDesc& st : d.sideTrails) {
        float sArc = 0.0f;
        float sSince = 1e9f;
        for (size_t i = 0; i + 1 < st.path.size(); ++i) {
            const float ax = st.path[i].x, az = st.path[i].z;
            const float bx = st.path[i + 1].x, bz = st.path[i + 1].z;
            const float dx = bx - ax, dz = bz - az;
            const float len = std::sqrt(dx * dx + dz * dz);
            if (len < 0.5f) continue;
            const float dirX = dx / len, dirZ = dz / len;
            const float yaw = std::atan2(dirX, dirZ);
            const float pxr = -dirZ, pzr = dirX;
            for (float t = 0.0f; t < len; t += 1.0f) {
                const float px = ax + dirX * t;
                const float pz = az + dirZ * t;
                if (sArc >= 4.0f && sSince >= 8.0f) {
                    for (int side = 0; side < 2; ++side) {
                        const float lx = px + (side ? -pxr : pxr) * 2.4f;
                        const float lz = pz + (side ? -pzr : pzr) * 2.4f;
                        const float h = terrain.HeightAt(lx, lz);
                        if (h < 0.35f || tooClose(lx, lz)) continue;
                        PropInstance inst{};
                        inst.position = XMFLOAT3(lx, h - 0.05f, lz);
                        inst.yaw = yaw;
                        inst.scale = kScale;
                        inst.tint = 0.5f;
                        inst.outline = 0.9f;
                        AddInstance(static_cast<uint32_t>(body), inst);
                        if (glow >= 0) {
                            PropInstance g{};
                            g.position = inst.position;
                            g.yaw = yaw;
                            g.scale = kScale;
                            g.outline = 0.0f;
                            AddInstance(static_cast<uint32_t>(glow), g);
                        }
                        BuildContactMesh(terrain, lx, lz, 0.55f, 0.20f);
                        ++placed;
                    }
                    sSince = 0.0f;
                }
                sSince += 1.0f;
                sArc += 1.0f;
            }
        }
    }

    LogInfo("参道灯笼线就绪：%d 尊装饰石灯笼（小号 %.1f 倍 + 常亮发光罩；路肩外 %.1f m，主引导由地形台地承担；含支线岔道加密灯）",
            placed, kScale, kOff);
}

// 批次2：神导光柱每帧驱动（位置贴地 + 阶段变色；与上次相同时不上传）
bool Props::UpdateBeacon(float x, float z, const XMFLOAT4& color, bool hide, Uploader& uploader,
                         const Terrain& terrain) {
    if (!m_gpuReady || m_beaconMesh < 0 || m_beaconMesh >= static_cast<int>(m_meshes.size())) return false;
    MeshData& m = m_meshes[static_cast<size_t>(m_beaconMesh)];
    if (m_beaconInst >= m.instances.size()) return false;

    bool changed = false;
    PropInstance& inst = m.instances[m_beaconInst];
    const float wantScale = hide ? 0.0f : 1.0f;
    const float wantY = hide ? -100.0f : (terrain.HeightAt(x, z) - 0.05f);
    if (std::fabs(inst.position.x - x) > 1e-3f || std::fabs(inst.position.z - z) > 1e-3f ||
        std::fabs(inst.position.y - wantY) > 1e-3f || std::fabs(inst.scale - wantScale) > 1e-3f) {
        inst.position = XMFLOAT3(x, wantY, z);
        inst.scale = wantScale;
        changed |= UploadInstances(static_cast<uint32_t>(m_beaconMesh), uploader);
    }

    if (!hide) {
        if (!m_beaconColorValid || std::fabs(color.x - m_beaconColor.x) > 1e-3f ||
            std::fabs(color.y - m_beaconColor.y) > 1e-3f || std::fabs(color.z - m_beaconColor.z) > 1e-3f) {
            for (PropVertex& v : m.verts) {
                v.color.x = color.x;
                v.color.y = color.y;
                v.color.z = color.z;
            }
            const uint64_t vbBytes = static_cast<uint64_t>(m.verts.size()) * sizeof(PropVertex);
            uploader.UploadBuffer(m.vb.Get(), m.verts.data(), vbBytes, 0,
                                  D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
            m_beaconColor = color;
            m_beaconColorValid = true;
            changed = true;
        }
    }
    return changed;
}

// 批次33：集齐四颗灵珠解锁的外观奖励——头顶灵珠光环（Setup 在 CreateGpu 之前；Update 每帧跟主角）
void Props::SetupHeroAura() {
    m_heroAuraMesh = FindMesh("hero_aura");
    if (m_heroAuraMesh < 0) {
        LogWarn("[外观] hero_aura 网格缺失，灵珠光环不显示");
        return;
    }
    MeshData& m = m_meshes[static_cast<size_t>(m_heroAuraMesh)];
    m.instances.clear();
    m.info.instanceCount = 0;
    m.info.outlineUsed = false;
    PropInstance inst{};
    inst.position = XMFLOAT3(0.0f, 0.0f, 0.0f);
    inst.yaw = 0.0f;
    inst.scale = 0.0f;   // 未解锁时隐藏
    inst.tint = 0.5f;
    inst.outline = 0.0f;
    AddInstance(static_cast<uint32_t>(m_heroAuraMesh), inst);
    LogInfo("[外观] 灵珠光环就绪（hero_aura 网格，集齐 4 颗灵珠后随主角显示）");
}

bool Props::UpdateHeroAura(float x, float y, float z, float yaw, float scale, Uploader& uploader) {
    if (!m_gpuReady || m_heroAuraMesh < 0 || m_heroAuraMesh >= static_cast<int>(m_meshes.size())) return false;
    MeshData& m = m_meshes[static_cast<size_t>(m_heroAuraMesh)];
    if (m.instances.empty()) return false;
    PropInstance& inst = m.instances[0];
    inst.position = XMFLOAT3(x, y, z);
    inst.yaw = yaw;
    inst.scale = scale;
    inst.outline = 0.0f;
    return UploadInstances(static_cast<uint32_t>(m_heroAuraMesh), uploader);
}

bool Props::SetHeroRewardAppearance(bool on, Uploader& uploader) {
    if (!m_gpuReady) return false;
    if (on == m_heroOutfitOn) return false;
    const int idx = FindMesh("hero");
    if (idx < 0) return false;
    MeshData& mesh = m_meshes[static_cast<size_t>(idx)];
    if (!mesh.vb || mesh.verts.size() != m_heroBaseColors.size() || m_heroBaseColors.empty()) return false;
    for (size_t i = 0; i < mesh.verts.size(); ++i) {
        const XMFLOAT4 c = m_heroBaseColors[i];
        const XMFLOAT2 ex = m_heroBaseExtras[i];
        if (on) {
            // 灵珠神装：按原始亮度向金白灵光靠拢（保留明暗层次），并给一点自发光
            const float lum = 0.30f * c.x + 0.55f * c.y + 0.15f * c.z;
            const float k = 0.46f * (0.35f + 0.65f * std::min(1.0f, lum * 1.5f));
            mesh.verts[i].color = XMFLOAT4(c.x + (1.20f - c.x) * k, c.y + (1.04f - c.y) * k,
                                           c.z + (0.56f - c.z) * k, c.w);
            mesh.verts[i].extra = XMFLOAT2(ex.x, 0.16f);
        } else {
            mesh.verts[i].color = c;
            mesh.verts[i].extra = ex;
        }
    }
    const uint64_t vbBytes = static_cast<uint64_t>(mesh.verts.size()) * sizeof(PropVertex);
    uploader.UploadBuffer(mesh.vb.Get(), mesh.verts.data(), vbBytes, 0,
                          D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    m_heroOutfitOn = on;
    LogInfo("[外观] 灵珠神装配色 %s（%zu 顶点）", on ? "启用" : "还原", mesh.verts.size());
    return true;
}

bool Props::UpdateHeroInstance(float x, float y, float z, float yaw, float scale, Uploader& uploader) {
    if (!m_gpuReady) return false;
    const int idx = FindMesh("hero");
    if (idx < 0) return false;
    MeshData& m = m_meshes[idx];
    if (m.instances.empty()) return false;
    PropInstance& inst = m.instances[0];
    inst.position = XMFLOAT3(x, y, z);
    inst.yaw = yaw;
    inst.scale = scale;
    const uint64_t instBytes = static_cast<uint64_t>(m.instances.size()) * sizeof(PropInstance);
    uploader.UploadBuffer(m.instVb.Get(), m.instances.data(), instBytes, 0,
                          D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    return true;
}

bool Props::UpdateBoatInstance(float x, float y, float z, float yaw, float bob, Uploader& uploader) {
    if (!m_gpuReady) return false;
    const int boatIdx = FindMesh("boat");
    if (boatIdx < 0) return false;
    MeshData& m = m_meshes[boatIdx];
    if (m.instances.empty()) return false;

    // 覆写第一个 boat 实例的位姿（CPU 侧）
    PropInstance& inst = m.instances[0];
    inst.position = XMFLOAT3(x, y, z);
    inst.yaw = yaw;
    inst.bob = bob;

    // 重建 instance VB（整份上传）
    const uint64_t instBytes = static_cast<uint64_t>(m.instances.size()) * sizeof(PropInstance);
    uploader.UploadBuffer(m.instVb.Get(), m.instances.data(), instBytes, 0,
                          D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    return true;
}

// ── P1 V-08：交互物实体化（Setup 在 Place 之后 / CreateGpu 之前；Sync 每帧按状态刷新实例） ──
void Props::SetupInteractables(const WorldRuntime& world, const Terrain& terrain) {
    m_interactBindings.clear();
    m_pendingBreaks.clear();
    const InteractableSystem& sys = world.Interactables();
    for (size_t i = 0; i < sys.Count(); ++i) {
        const uint16_t idx = static_cast<uint16_t>(i);
        const InteractableDesc& d = sys.Desc(idx);
        InteractBinding b{};
        b.sysIndex = idx;
        b.kind = static_cast<uint8_t>(d.kind);
        const float h = terrain.HeightAt(d.x, d.z);

        if (d.kind == InteractKind::Light) {
            // 批次4：存档灯用专属「save_lantern」大号精美网格（体积更大、双层基座 + 三层屋檐 + 金宝珠 + 檐铃），
            //   与参道小号装饰石灯笼（stone_lantern ×0.8）明显区分；缺网格时回退旧 stone_lantern ×1.45。
            const int ornate = FindMesh("save_lantern");
            const bool useOrnate = (ornate >= 0);
            const int body = useOrnate ? ornate : FindMesh("stone_lantern");
            const float bodyScale = useOrnate ? 1.0f : 1.45f;   // save_lantern 本地尺寸即世界米
            const float bodySink = useOrnate ? 0.14f : 0.08f;   // 大基座略多埋一点，贴坡不悬空
            b.bodyScale = bodyScale;
            if (body >= 0) {
                PropInstance inst{};
                inst.position = XMFLOAT3(d.x, h - bodySink, d.z);
                inst.yaw = 0.0f;
                inst.scale = bodyScale;
                inst.tint = 0.5f;
                inst.outline = 1.0f;
                b.bodyMesh = body;
                b.bodyInst = static_cast<uint32_t>(m_meshes[body].instances.size());
                AddInstance(static_cast<uint32_t>(body), inst);
                m_meshes[body].info.outlineUsed = true;
            }
            const int glow = useOrnate ? FindMesh("save_lantern_glow") : FindMesh("lantern_glow");
            if (glow >= 0) {
                PropInstance g{};
                // 与灯体同落点同朝向同缩放：发光罩套在灯室纸窗外侧
                g.position = XMFLOAT3(d.x, h - bodySink, d.z);
                g.yaw = 0.0f;
                g.scale = 0.0f;   // 未点燃：隐藏；Done 后显形（scale = bodyScale）
                g.outline = 0.0f;
                b.glowMesh = glow;
                b.glowInst = static_cast<uint32_t>(m_meshes[glow].instances.size());
                AddInstance(static_cast<uint32_t>(glow), g);
            }
            BuildContactMesh(terrain, d.x, d.z, useOrnate ? 1.05f : 0.75f, 0.28f);
        } else if (d.kind == InteractKind::Break) {
            const int body = FindMesh("rock_block");
            if (body >= 0) {
                PropInstance inst{};
                inst.position = XMFLOAT3(d.x, h - 0.12f, d.z);
                inst.yaw = 0.55f;
                inst.scale = 1.5f;
                inst.tint = 0.5f;
                inst.outline = 1.0f;
                b.bodyMesh = body;
                b.bodyInst = static_cast<uint32_t>(m_meshes[body].instances.size());
                AddInstance(static_cast<uint32_t>(body), inst);
                m_meshes[body].info.outlineUsed = true;
            }
            // P4 V-31：岩体底部接触暗边——半径取到轮廓外（rock_block 半宽 ≈0.99 m、对角 ≈1.26 m），
            //   否则暗斑会整块压在岩体下面而看不见；击碎后由 SyncInteractables 熄灭
            b.contactRadius = 1.85f;
            b.contactStrength = 0.50f;
            b.contactApplied = b.contactStrength;
            b.contactAnchorX = d.x;
            b.contactAnchorZ = d.z;
            b.contactBaseVertex = static_cast<int>(BuildContactMesh(terrain, d.x, d.z, b.contactRadius,
                                                                   b.contactStrength));
        } else if (d.kind == InteractKind::Push) {
            const int body = FindMesh("stone_block");
            if (body >= 0) {
                PropInstance inst{};
                inst.position = XMFLOAT3(d.x, h - 0.08f, d.z);
                inst.yaw = 0.0f;
                inst.scale = 1.25f;
                inst.tint = 0.5f;
                inst.outline = 1.0f;
                b.bodyMesh = body;
                b.bodyInst = static_cast<uint32_t>(m_meshes[body].instances.size());
                AddInstance(static_cast<uint32_t>(body), inst);
                m_meshes[body].info.outlineUsed = true;
            }
            b.lastPushX = d.x;   // B-10：实例就摆在起点，记录初始落点
            b.lastPushZ = d.z;
            // P4 V-31：石块底部接触暗边（stone_block 对角半宽 ≈0.85 m；每推进一档跟着搬家）
            b.contactRadius = 1.35f;
            b.contactStrength = 0.46f;
            b.contactBaseVertex = static_cast<int>(BuildContactMesh(terrain, d.x, d.z, b.contactRadius,
                                                                   b.contactStrength));
        } else if (d.kind == InteractKind::Altar) {
            // 批次33：山顶神祠祈愿装置——朝向岛心（面向参道来路）；悬浮灵珠 glow 子网格随解锁显形
            const float yaw = std::atan2(world.Desc().summit.x - d.x, world.Desc().summit.z - d.z);
            const int body = FindMesh("summit_altar");
            if (body >= 0) {
                PropInstance inst{};
                inst.position = XMFLOAT3(d.x, h - 0.05f, d.z);
                inst.yaw = yaw;
                inst.scale = 1.0f;
                inst.tint = 0.5f;
                inst.outline = 1.0f;
                b.bodyMesh = body;
                b.bodyInst = static_cast<uint32_t>(m_meshes[body].instances.size());
                AddInstance(static_cast<uint32_t>(body), inst);
                m_meshes[body].info.outlineUsed = true;
            }
            const int glow = FindMesh("summit_altar_glow");
            if (glow >= 0) {
                PropInstance g{};
                g.position = XMFLOAT3(d.x, h - 0.05f, d.z);
                g.yaw = yaw;
                g.scale = 0.0f;   // 初始 Locked：灵珠隐藏；五门完成后 SyncInteractables 显形
                g.tint = 0.5f;
                g.outline = 0.0f;
                b.glowMesh = glow;
                b.glowInst = static_cast<uint32_t>(m_meshes[glow].instances.size());
                AddInstance(static_cast<uint32_t>(glow), g);
            }
            b.contactRadius = 1.55f;
            b.contactStrength = 0.44f;
            b.contactApplied = b.contactStrength;
            b.contactAnchorX = d.x;
            b.contactAnchorZ = d.z;
            b.contactBaseVertex = static_cast<int>(BuildContactMesh(terrain, d.x, d.z, b.contactRadius,
                                                                   b.contactStrength));
        }
        // 批次7：物理阻门（Break/Push）带前置时套「封印光栅」——Locked 期间显形（一眼看出这道门现在过不去），
        //   前置完成后由 SyncInteractables 收起。
        if ((d.kind == InteractKind::Break || d.kind == InteractKind::Push) && !d.requiresId.empty()) {
            const int seal = FindMesh("lock_seal");
            if (seal >= 0) {
                PropInstance s{};
                s.position = XMFLOAT3(d.x, h - 0.12f, d.z);
                s.yaw = 0.0f;
                b.sealScale = (d.kind == InteractKind::Push) ? 0.70f : 1.25f;
                s.scale = b.sealScale;   // requiresId 非空 → 初始为 Locked；首帧同步按真实状态纠正
                s.outline = 1.0f;
                b.sealMesh = seal;
                b.sealInst = static_cast<uint32_t>(m_meshes[seal].instances.size());
                AddInstance(static_cast<uint32_t>(seal), s);
                m_meshes[seal].info.outlineUsed = true;
            }
        }
        m_interactBindings.push_back(b);
        LogInfo("交互物实体 %s [%u] @(%.1f, %.1f) h=%.2f mesh=%d seal=%d", d.id.c_str(), b.kind, d.x, d.z, h,
                b.bodyMesh, b.sealMesh);
    }
}

bool Props::UploadInstances(uint32_t meshIndex, Uploader& uploader) {
    if (meshIndex >= m_meshes.size()) return false;
    MeshData& m = m_meshes[meshIndex];
    if (!m.instVb || m.instances.empty()) return false;
    const uint64_t instBytes = static_cast<uint64_t>(m.instances.size()) * sizeof(PropInstance);
    uploader.UploadBuffer(m.instVb.Get(), m.instances.data(), instBytes, 0,
                          D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    return true;
}

bool Props::SyncInteractables(const WorldRuntime& world, const Terrain& terrain, Uploader& uploader) {
    if (!m_gpuReady) return false;
    const InteractableSystem& sys = world.Interactables();
    bool changed = false;
    for (InteractBinding& b : m_interactBindings) {
        if (b.sysIndex >= sys.Count()) continue;
        const InteractState st = sys.State(b.sysIndex);
        const bool stateChanged = (static_cast<int>(st) != b.lastState);
        // B-10：石块在 Available 状态下也会一档一档移动，位置变化同样要同步
        if (!stateChanged && b.kind != static_cast<uint8_t>(InteractKind::Push)) continue;
        b.lastState = static_cast<int>(st);
        const bool done = (st == InteractState::Done);
        // 批次7：封印光栅随状态显隐（Locked 显形 / Available·Done 收起）
        if (b.sealMesh >= 0 && b.sealMesh < static_cast<int>(m_meshes.size())) {
            MeshData& sm = m_meshes[static_cast<size_t>(b.sealMesh)];
            if (b.sealInst < sm.instances.size()) {
                const float want = (st == InteractState::Locked) ? b.sealScale : 0.0f;
                if (std::fabs(sm.instances[b.sealInst].scale - want) > 1e-3f) {
                    sm.instances[b.sealInst].scale = want;
                    changed |= UploadInstances(static_cast<uint32_t>(b.sealMesh), uploader);
                }
            }
        }

        if (b.kind == static_cast<uint8_t>(InteractKind::Light)) {
            if (b.glowMesh >= 0 && b.glowMesh < static_cast<int>(m_meshes.size())) {
                MeshData& m = m_meshes[static_cast<size_t>(b.glowMesh)];
                if (b.glowInst < m.instances.size()) {
                    m.instances[b.glowInst].scale = done ? b.bodyScale : 0.0f;   // 与灯体同缩放，盖在灯室纸窗外侧
                    changed |= UploadInstances(static_cast<uint32_t>(b.glowMesh), uploader);
                }
            }
        } else if (b.kind == static_cast<uint8_t>(InteractKind::Break)) {
            if (b.bodyMesh >= 0 && b.bodyMesh < static_cast<int>(m_meshes.size())) {
                MeshData& m = m_meshes[static_cast<size_t>(b.bodyMesh)];
                if (b.bodyInst < m.instances.size()) {
                    if (done && stateChanged) {
                        // P1 V-08 收尾：击碎瞬间记下岩体中心（rock_block 高 1.16 × scale 1.5 ≈ 1.74 m），
                        // 交给 Renderer 播碎石粒子；隐藏逻辑保持原样
                        const XMFLOAT3 p = m.instances[b.bodyInst].position;
                        m_pendingBreaks.push_back(BreakBurst{p.x, p.y + 0.75f, p.z});
                    }
                    m.instances[b.bodyInst].scale = done ? 0.0f : 1.5f;   // 击碎 → 隐藏
                    changed |= UploadInstances(static_cast<uint32_t>(b.bodyMesh), uploader);
                    // P4 V-31：岩体没了，脚下暗边一起熄掉（避免原地留一块黑影）；重开（V-19）岩体回来时再补上
                    if (b.contactBaseVertex >= 0) {
                        const float want = done ? 0.0f : b.contactStrength;
                        if (std::fabs(want - b.contactApplied) > 1e-3f) {
                            FillContactBlob(m_contactVerts.data() + b.contactBaseVertex, terrain,
                                            b.contactAnchorX, b.contactAnchorZ, b.contactRadius, want);
                            UploadContacts(uploader, static_cast<uint32_t>(b.contactBaseVertex), 9);
                            b.contactApplied = want;
                        }
                    }
                }
            }
        } else if (b.kind == static_cast<uint8_t>(InteractKind::Altar)) {
            // 批次33：神祠装置悬浮灵珠——Locked 隐藏 / Available 显形 / Done 更亮更大
            if (b.glowMesh >= 0 && b.glowMesh < static_cast<int>(m_meshes.size())) {
                MeshData& gm = m_meshes[static_cast<size_t>(b.glowMesh)];
                if (b.glowInst < gm.instances.size()) {
                    const float want = (st == InteractState::Locked) ? 0.0f : (st == InteractState::Done ? 1.30f : 1.0f);
                    if (std::fabs(gm.instances[b.glowInst].scale - want) > 1e-3f) {
                        gm.instances[b.glowInst].scale = want;
                        changed |= UploadInstances(static_cast<uint32_t>(b.glowMesh), uploader);
                    }
                }
            }
        } else if (b.kind == static_cast<uint8_t>(InteractKind::Push)) {
            if (b.bodyMesh >= 0 && b.bodyMesh < static_cast<int>(m_meshes.size())) {
                MeshData& m = m_meshes[static_cast<size_t>(b.bodyMesh)];
                if (b.bodyInst < m.instances.size()) {
                    float wx = 0.0f, wz = 0.0f;
                    world.InteractableWorldPos(b.sysIndex, wx, wz);
                    if (std::fabs(wx - b.lastPushX) < 1e-3f && std::fabs(wz - b.lastPushZ) < 1e-3f) continue;
                    b.lastPushX = wx;
                    b.lastPushZ = wz;
                    m.instances[b.bodyInst].position = XMFLOAT3(wx, terrain.HeightAt(wx, wz) - 0.08f, wz);
                    changed |= UploadInstances(static_cast<uint32_t>(b.bodyMesh), uploader);
                    // P4 V-31：石块底下的接触暗边跟着走（否则原地留一块黑影、石头却悬空）
                    if (b.contactBaseVertex >= 0) {
                        FillContactBlob(m_contactVerts.data() + b.contactBaseVertex, terrain, wx, wz,
                                        b.contactRadius, b.contactStrength);
                        UploadContacts(uploader, static_cast<uint32_t>(b.contactBaseVertex), 9);
                    }
                }
            }
        }
    }
    return changed;
}

uint32_t Props::InstanceTotal() const {
    uint32_t n = 0;
    for (const MeshData& m : m_meshes) n += static_cast<uint32_t>(m.instances.size());
    return n;
}

uint32_t Props::ActiveMeshCount() const {
    uint32_t n = 0;
    for (const MeshData& m : m_meshes) {
        if (!m.instances.empty()) ++n;
    }
    return n;
}

uint32_t Props::OutlineMeshCount() const {
    uint32_t n = 0;
    for (const MeshData& m : m_meshes) {
        if (!m.instances.empty() && m.info.outlineUsed) ++n;
    }
    return n;
}

void Props::AddInstance(uint32_t meshIndex, const PropInstance& inst) {
    MeshData& m = m_meshes[meshIndex];
    m.instances.push_back(inst);
    m.info.instanceCount = static_cast<uint32_t>(m.instances.size());
}

void Props::FillContactBlob(ContactVertex* out, const Terrain& terrain, float x, float z, float radius,
                            float strength) {
    constexpr int N = 3;  // 3×3 网格贴合地形起伏
    for (int iz = 0; iz < N; ++iz) {
        for (int ix = 0; ix < N; ++ix) {
            const float u = -1.0f + 2.0f * static_cast<float>(ix) / static_cast<float>(N - 1);
            const float v = -1.0f + 2.0f * static_cast<float>(iz) / static_cast<float>(N - 1);
            const float px = x + u * radius;
            const float pz = z + v * radius;
            ContactVertex& cv = out[iz * N + ix];
            cv.position = XMFLOAT3(px, terrain.HeightAt(px, pz) + 0.07f, pz);
            cv.uv = XMFLOAT2(u, v);
            cv.strength = strength;
            cv.pad = 0.0f;
        }
    }
}

uint32_t Props::BuildContactMesh(const Terrain& terrain, float x, float z, float radius, float strength) {
    constexpr int N = 3;
    const uint32_t base = static_cast<uint32_t>(m_contactVerts.size());
    m_contactVerts.resize(base + static_cast<size_t>(N * N));
    FillContactBlob(m_contactVerts.data() + base, terrain, x, z, radius, strength);
    for (int iz = 0; iz < N - 1; ++iz) {
        for (int ix = 0; ix < N - 1; ++ix) {
            const uint32_t a = base + static_cast<uint32_t>(iz * N + ix);
            const uint32_t b = a + 1;
            const uint32_t c = a + static_cast<uint32_t>(N);
            const uint32_t d = c + 1;
            m_contactIndices.push_back(a);
            m_contactIndices.push_back(b);
            m_contactIndices.push_back(c);
            m_contactIndices.push_back(b);
            m_contactIndices.push_back(d);
            m_contactIndices.push_back(c);
        }
    }
    ++m_contactCount;
    return base;
}

void Props::UploadContacts(Uploader& uploader, uint32_t baseVertex, uint32_t vertexCount) {
    if (!m_contactVb || baseVertex >= m_contactVerts.size()) return;
    const uint32_t avail = static_cast<uint32_t>(m_contactVerts.size()) - baseVertex;
    const uint32_t count = std::min(vertexCount, avail);
    const uint64_t offset = static_cast<uint64_t>(baseVertex) * sizeof(ContactVertex);
    const uint64_t bytes = static_cast<uint64_t>(count) * sizeof(ContactVertex);
    uploader.UploadBuffer(m_contactVb.Get(), m_contactVerts.data() + baseVertex, bytes, offset,
                          D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
}

bool Props::UpdateHeroContact(const Terrain& terrain, float x, float z, float radius, float strength,
                              Uploader& uploader) {
    if (!m_gpuReady || !m_heroContactVb || m_heroContactVerts.size() < 9) return false;
    FillContactBlob(m_heroContactVerts.data(), terrain, x, z, radius, strength);
    const uint64_t bytes = static_cast<uint64_t>(m_heroContactVerts.size()) * sizeof(ContactVertex);
    uploader.UploadBuffer(m_heroContactVb.Get(), m_heroContactVerts.data(), bytes, 0,
                          D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    return true;
}

// ─────────────────────────────────────────────────────────────
// 摆放：按地形规则 + 植被避让，所有落点都由地形高度场决定
// ─────────────────────────────────────────────────────────────
void Props::Place(const Terrain& terrain, const Vegetation& vegetation, uint32_t seed, bool excludeBoat) {
    for (MeshData& m : m_meshes) {
        // P1（H-04 提前修）：hero 是动态网格（UpdateHeroInstance 驱动），不能清掉占位实例，否则主角不渲染
        if (m.info.name == "hero") continue;
        m.instances.clear();
        m.info.instanceCount = 0;
        m.info.outlineUsed = false;
    }
    m_contactVerts.clear();
    m_contactIndices.clear();
    m_contactCount = 0;
    m_boatCount = 0;
    m_triangleCount = 0;
    m_outlineTris = 0;
    if (m_meshes.empty()) return;

    Rng rng(seed ^ 0x5EED1234u);
    struct Anchor {
        float x, z, r;
    };
    std::vector<Anchor> anchors;
    auto freeOfAnchors = [&](float x, float z, float r) {
        for (const Anchor& a : anchors) {
            if (Dist2D(x, z, a.x, a.z) < a.r + r) return false;
        }
        return true;
    };

    const int iToriiL = FindMesh("torii_large");
    const int iBench = FindMesh("bench");
    const int iWell = FindMesh("water_well");
    const int iHokora = FindMesh("hokora");
    const int iJizo = FindMesh("jizo");
    const int iSakura = FindMesh("sakura_a");
    const int iBridge = FindMesh("small_bridge");
    const int iFence = FindMesh("fence_wood");
    const int iWall = FindMesh("stone_wall");
    const int iLog = FindMesh("log");
    const int iReeds = FindMesh("reeds");
    const int iBamboo = FindMesh("bamboo_clump");
    const int iBoat = FindMesh("boat");

    // 通用落点：高度取地形高度（可加下沉量），随机朝向/缩放/明度
    auto placeAt = [&](int mesh, float x, float z, float yaw, float scale, float sink, float outline,
                       float sway, float bob, float contactStrength, float contactRadiusScale) {
        if (mesh < 0) return;
        const uint32_t mi = static_cast<uint32_t>(mesh);
        const MeshData& m = m_meshes[mi];
        PropInstance inst{};
        inst.position = XMFLOAT3(x, terrain.HeightAt(x, z) - sink, z);
        inst.yaw = yaw;
        inst.scale = scale;
        inst.bob = bob;
        inst.sway = sway;
        inst.tint = rng.Unit();
        inst.outline = outline;
        AddInstance(mi, inst);

        if (contactStrength > 0.0f) {
            const float w = m.info.bboxMax.x - m.info.bboxMin.x;
            const float d = m.info.bboxMax.z - m.info.bboxMin.z;
            const float r = std::clamp(0.5f * std::max(w, d) * scale * contactRadiusScale, 0.35f, 3.6f);
            BuildContactMesh(terrain, x, z, r, contactStrength);
        }
    };

    // 比例基准：M4 首测（17:35）整套道具相对 400m 海岛偏小，俯瞰像散落的玩具；
    // 统一放大到 1.5 倍左右（各类略有出入），摆位偏移量同步放大，避免放大后互相穿模。
    constexpr float kS = 1.5f;

    // ── 1) 鸟居：山脊上的平坦草地（尽量高、尽量平） ──
    float toriiX = 0.0f, toriiZ = 0.0f, toriiYaw = 0.0f;
    bool hasTorii = false;
    if (iToriiL >= 0) {
        float bestScore = -1e30f;
        float bx = 0.0f, bz = 0.0f;
        ScanGrid(terrain, 95.0f, 1.0f, [&](float x, float z, float h, const XMFLOAT3& n, const XMFLOAT4& sp) {
            if (h < 20.0f || n.y < 0.93f || sp.z < 0.35f) return;
            const float score = h + 14.0f * n.y + 4.0f * sp.z - 0.002f * (x * x + z * z);
            if (score > bestScore) {
                bestScore = score;
                bx = x;
                bz = z;
            }
        });
        if (bestScore > -1e29f) {
            hasTorii = true;
            toriiX = bx;
            toriiZ = bz;
            // 朝向默认机位方向（相机在 yaw≈0.63 rad 方位上），local +z → (sin, cos)
            toriiYaw = 0.63f + kPi;
            placeAt(iToriiL, toriiX, toriiZ, toriiYaw, 1.6f, 0.14f, 1.0f, 0.0f, 0.0f, 0.32f, 0.62f);
            anchors.push_back({toriiX, toriiZ, 7.5f});
        }
    }

    const float fwdX = std::sin(toriiYaw), fwdZ = std::cos(toriiYaw);   // 鸟居正面方向
    const float rightX = std::cos(toriiYaw), rightZ = -std::sin(toriiYaw);

    // 鸟居旁石墙/地藏（P1：装饰石灯已全部移除——场景里只保留唯一可交互的石灯，避免同款外观却按 E 无反应；
    //   rng.Unit() 仍消耗一次，保持后续道具随机序列与旧版一致）
    if (hasTorii) {
        (void)rng.Unit();   // 旧：鸟居左石灯 tint
        (void)rng.Unit();   // 旧：鸟居右石灯 tint
        if (iWall >= 0) {
            placeAt(iWall, toriiX + rightX * 8.2f + fwdX * 4.8f, toriiZ + rightZ * 8.2f + fwdZ * 4.8f,
                    toriiYaw, 1.5f, 0.16f, 1.0f, 0.0f, 0.0f, 0.24f, 0.55f);
            placeAt(iWall, toriiX - rightX * 8.2f + fwdX * 4.8f, toriiZ - rightZ * 8.2f + fwdZ * 4.8f,
                    toriiYaw, 1.5f, 0.16f, 1.0f, 0.0f, 0.0f, 0.24f, 0.55f);
        }
        if (iJizo >= 0) {
            placeAt(iJizo, toriiX + rightX * 3.0f + fwdX * 7.6f, toriiZ + rightZ * 3.0f + fwdZ * 7.6f,
                    toriiYaw, 1.5f, 0.08f, 1.0f, 0.0f, 0.0f, 0.24f, 0.6f);
        }
    }

    // 批次26：环岛支线「环岛巡礼」奖励——东岬观景点旁小神祠（固定摆位，位于环线土路外侧，不占路面）
    if (iHokora >= 0) {
        const float sx = 77.0f, sz = 14.0f;
        placeAt(iHokora, sx, sz, 2.35f, 1.5f, 0.09f, 1.0f, 0.0f, 0.0f, 0.30f, 0.60f);
        anchors.push_back({sx, sz, 4.0f});
    }

    // ── 2) 水井：中坡较平的草地空地 ──
    // 批次11：水井/小祠/木栅栏是旧自由探索时期的点缀，不在新线形主线上 → 移除（不再摆放）
    constexpr bool kLegacyScenic = false;
    float wellX = 0.0f, wellZ = 0.0f;
    bool hasWell = false;
    if (kLegacyScenic && iWell >= 0) {
        float bestScore = -1e30f;
        float bx = 0.0f, bz = 0.0f;
        ScanGrid(terrain, 78.0f, 1.0f, [&](float x, float z, float h, const XMFLOAT3& n, const XMFLOAT4& sp) {
            if (h < 6.0f || h > 18.0f || n.y < 0.965f || sp.z < 0.65f) return;
            if (terrain.TrailWeightAt(x, z) > 0.05f) return;   // 批次4：水井不占路面
            if (hasTorii && Dist2D(x, z, toriiX, toriiZ) < 16.0f) return;
            if (!freeOfAnchors(x, z, 4.0f * kS)) return;
            if (NearVegetation(vegetation, x, z, 4.6f * kS, 2.2f * kS, 1.8f * kS)) return;
            const float score = 12.0f * n.y + 5.0f * sp.z - 0.35f * std::fabs(h - 11.0f) - 0.01f * (x * x + z * z);
            if (score > bestScore) {
                bestScore = score;
                bx = x;
                bz = z;
            }
        });
        if (bestScore > -1e29f) {
            hasWell = true;
            wellX = bx;
            wellZ = bz;
            placeAt(iWell, wellX, wellZ, rng.Range(0.0f, 2.0f * kPi), 1.5f, 0.09f, 1.0f, 0.0f, 0.0f, 0.30f, 0.60f);
            anchors.push_back({wellX, wellZ, 3.2f * kS});

            if (iHokora >= 0) {
                // 小祠放在水井旁较平的一侧，面向水井
                float bestNy = -1.0f, hx = wellX, hz = wellZ;
                for (int k = 0; k < 12; ++k) {
                    const float a = 2.0f * kPi * k / 12.0f;
                    const float cx = wellX + std::cos(a) * 3.8f * kS;
                    const float cz = wellZ + std::sin(a) * 3.8f * kS;
                    const float ny = terrain.NormalAt(cx, cz).y;
                    if (terrain.HeightAt(cx, cz) > 2.0f && ny > bestNy &&
                        !NearVegetation(vegetation, cx, cz, 2.6f * kS, 1.6f * kS, 1.2f * kS)) {
                        bestNy = ny;
                        hx = cx;
                        hz = cz;
                    }
                }
                const float yaw = std::atan2(wellX - hx, wellZ - hz);  // local +z 朝向水井
                placeAt(iHokora, hx, hz, yaw, 1.5f, 0.09f, 1.0f, 0.0f, 0.0f, 0.28f, 0.60f);
                anchors.push_back({hx, hz, 2.0f * kS});
                if (FindMesh("stone_lantern") >= 0) (void)rng.Unit();   // 旧：井旁石灯 tint（P1 起不再摆装饰石灯）
            }
            if (iFence >= 0) {
                // 水井后方一小段木栅栏（两段相接）
                const float fx = wellX - std::cos(0.6f) * 3.4f * kS;
                const float fz = wellZ - std::sin(0.6f) * 3.4f * kS;
                const float px = -std::sin(0.6f), pz = std::cos(0.6f);  // 栅栏走向（local +x → (cos yaw, -sin yaw)）
                const float yaw = std::atan2(-pz, px);
                placeAt(iFence, fx - px * 1.03f * kS, fz - pz * 1.03f * kS, yaw, 1.5f, 0.09f, 0.9f, 0.0f, 0.0f, 0.22f, 0.5f);
                placeAt(iFence, fx + px * 1.03f * kS, fz + pz * 1.03f * kS, yaw, 1.5f, 0.09f, 0.9f, 0.0f, 0.0f, 0.22f, 0.5f);
            }
        }
    }

    // ── 3) 长椅 ×2：沙滩上缘的草坡，面朝大海（下坡方向） ──
    float benchX[2] = {}, benchZ[2] = {}, benchYaw[2] = {};
    int benchCount = 0;
    // 批次11：长椅×2 + 地藏是旧海滩观景点的点缀，不在新主线上 → 移除
    if (kLegacyScenic && iBench >= 0) {
        for (int pass = 0; pass < 2; ++pass) {
            float bestScore = -1e30f;
            float bx = 0.0f, bz = 0.0f;
            ScanGrid(terrain, 172.0f, 1.0f, [&](float x, float z, float h, const XMFLOAT3& n, const XMFLOAT4& sp) {
                if (h < 2.0f || h > 4.6f || n.y < 0.86f) return;
                if (terrain.TrailWeightAt(x, z) > 0.05f) return;   // 批次4：长椅不占路面
                if (sp.y + sp.z < 0.55f) return;  // 草/沙交界
                if (hasTorii && Dist2D(x, z, toriiX, toriiZ) < 26.0f) return;
                if (hasWell && Dist2D(x, z, wellX, wellZ) < 14.0f) return;
                if (!freeOfAnchors(x, z, 2.5f * kS)) return;
                if (NearVegetation(vegetation, x, z, 3.4f * kS, 1.8f * kS, 1.5f * kS)) return;
                if (pass == 1 && benchCount == 1 && Dist2D(x, z, benchX[0], benchZ[0]) < 24.0f) return;
                const float score = 10.0f * n.y - 0.8f * std::fabs(h - 3.2f) + 2.0f * sp.y;
                if (score > bestScore) {
                    bestScore = score;
                    bx = x;
                    bz = z;
                }
            });
            if (bestScore <= -1e29f) break;
            // 面朝下坡（海）
            const float e = 1.5f;
            const float gx = terrain.HeightAt(bx + e, bz) - terrain.HeightAt(bx - e, bz);
            const float gz = terrain.HeightAt(bx, bz + e) - terrain.HeightAt(bx, bz - e);
            const float yaw = std::atan2(-gx, -gz);  // local +z 朝下坡
            placeAt(iBench, bx, bz, yaw, 1.5f, 0.08f, 1.0f, 0.0f, 0.0f, 0.26f, 0.62f);
            anchors.push_back({bx, bz, 2.0f * kS});
            benchX[benchCount] = bx;
            benchZ[benchCount] = bz;
            benchYaw[benchCount] = yaw;
            ++benchCount;
        }
        // P1：长椅旁不再摆装饰石灯（旧石灯实例与唯一可交互石灯同款外观，玩家会对着装饰灯按 E 却无反应）。
        // 保留 rng.Unit() 消耗，使后续道具随机序列与旧版一致。
        if (benchCount >= 1) (void)rng.Unit();
        if (benchCount >= 2 && iJizo >= 0) {
            // 第二张长椅旁的地藏
            const float jx = benchX[1] - std::sin(benchYaw[1]) * 1.4f * kS - std::cos(benchYaw[1]) * 1.5f * kS;
            const float jz = benchZ[1] - std::cos(benchYaw[1]) * 1.4f * kS + std::sin(benchYaw[1]) * 1.5f * kS;
            if (terrain.HeightAt(jx, jz) > 1.2f) {
                placeAt(iJizo, jx, jz, benchYaw[1], 1.5f, 0.08f, 1.0f, 0.0f, 0.0f, 0.24f, 0.6f);
            }
        }
    }

    // ── 4) 樱花树 ×3：中坡草地，彼此拉开距离 ──
    if (iSakura >= 0) {
        float sx[3] = {}, sz[3] = {};
        int placed = 0;
        for (int pass = 0; pass < 3; ++pass) {
            float bestScore = -1e30f;
            float bx = 0.0f, bz = 0.0f;
            ScanGrid(terrain, 88.0f, 1.2f, [&](float x, float z, float h, const XMFLOAT3& n, const XMFLOAT4& sp) {
                if (h < 5.0f || h > 24.0f || n.y < 0.90f || sp.z < 0.55f) return;
                if (terrain.TrailWeightAt(x, z) > 0.05f) return;   // 批次4：樱花树不占路面
                if (!freeOfAnchors(x, z, 6.5f * kS)) return;
                if (NearVegetation(vegetation, x, z, 5.2f * kS, 2.2f * kS, 1.6f * kS)) return;
                for (int k = 0; k < placed; ++k) {
                    if (Dist2D(x, z, sx[k], sz[k]) < 20.0f) return;
                }
                const float score = 8.0f * n.y + 4.0f * sp.z - 0.18f * std::fabs(h - 12.0f) + rng.Unit() * 2.5f;
                if (score > bestScore) {
                    bestScore = score;
                    bx = x;
                    bz = z;
                }
            });
            if (bestScore <= -1e29f) break;
            const float scale = rng.Range(1.35f, 1.68f);
            placeAt(iSakura, bx, bz, rng.Range(0.0f, 2.0f * kPi), scale, 0.16f, 0.9f, 0.30f, 0.0f, 0.24f, 0.52f);
            anchors.push_back({bx, bz, 4.5f * kS});
            sx[placed] = bx;
            sz[placed] = bz;
            ++placed;
        }
    }

    // ── 5) 竹丛：中坡一丛 ──
    if (iBamboo >= 0) {
        float bestScore = -1e30f;
        float bx = 0.0f, bz = 0.0f;
        ScanGrid(terrain, 80.0f, 1.2f, [&](float x, float z, float h, const XMFLOAT3& n, const XMFLOAT4& sp) {
            if (h < 4.0f || h > 15.0f || n.y < 0.92f || sp.z < 0.6f) return;
            if (terrain.TrailWeightAt(x, z) > 0.05f) return;   // 批次4：竹丛不占路面
            if (!freeOfAnchors(x, z, 5.0f * kS)) return;
            if (NearVegetation(vegetation, x, z, 5.0f * kS, 2.0f * kS, 1.5f * kS)) return;
            const float score = 8.0f * n.y - 0.2f * std::fabs(h - 8.0f) + rng.Unit() * 3.0f;
            if (score > bestScore) {
                bestScore = score;
                bx = x;
                bz = z;
            }
        });
        if (bestScore > -1e29f) {
            placeAt(iBamboo, bx, bz, rng.Range(0.0f, 2.0f * kPi), rng.Range(1.4f, 1.65f), 0.10f, 0.0f, 0.34f, 0.0f,
                    0.22f, 0.42f);
            anchors.push_back({bx, bz, 3.5f * kS});
        }
    }

    // ── 6) 倒木 ×2：林缘草地 ──
    if (iLog >= 0) {
        for (int pass = 0; pass < 2; ++pass) {
            float bestScore = -1e30f;
            float bx = 0.0f, bz = 0.0f;
            ScanGrid(terrain, 80.0f, 1.5f, [&](float x, float z, float h, const XMFLOAT3& n, const XMFLOAT4& sp) {
                if (h < 4.0f || h > 22.0f || n.y < 0.90f || sp.z < 0.5f) return;
                if (terrain.TrailWeightAt(x, z) > 0.05f) return;   // 批次4：倒木不占路面
                if (!freeOfAnchors(x, z, 3.0f * kS)) return;
                if (NearVegetation(vegetation, x, z, 2.0f * kS, 1.4f * kS, 1.0f * kS)) return;
                const float score = 8.0f * n.y + rng.Unit() * 4.0f;
                if (score > bestScore) {
                    bestScore = score;
                    bx = x;
                    bz = z;
                }
            });
            if (bestScore <= -1e29f) break;
            placeAt(iLog, bx, bz, rng.Range(0.0f, 2.0f * kPi), rng.Range(1.35f, 1.72f), 0.14f, 0.8f, 0.0f, 0.0f, 0.24f,
                    0.55f);
            anchors.push_back({bx, bz, 2.4f * kS});
        }
    }

    // ── 7) 木拱桥：岸线处，沿径向跨过水线（内端踩沙、外端探入浅水） ──
    float bridgeX = 0.0f, bridgeZ = 0.0f, bridgeYaw = 0.0f;
    bool hasBridge = false;
    // 批次11：东侧岸线的小木拱桥（旧环岛时期装饰）不在新主线上 → 移除
    if (kLegacyScenic && iBridge >= 0) {
        float bestScore = -1e30f;
        float bx = 0.0f, bz = 0.0f;
        ScanGrid(terrain, 172.0f, 1.5f, [&](float x, float z, float h, const XMFLOAT3& n, const XMFLOAT4& sp) {
            if (h < 0.25f || h > 0.85f) return;
            if (n.y < 0.80f) return;
            const float len = std::sqrt(x * x + z * z);
            if (len < 1.0f) return;
            const float rx = x / len, rz = z / len;
            const float hIn = terrain.HeightAt(x - rx * 5.0f, z - rz * 5.0f);
            const float hOut = terrain.HeightAt(x + rx * 5.0f, z + rz * 5.0f);
            if (hIn < 0.8f || hIn > 3.2f) return;   // 内端要落在沙滩上
            if (hOut > -0.25f || hOut < -3.0f) return;  // 外端要在浅水里
            if (NearVegetation(vegetation, x, z, 3.0f * kS, 1.6f * kS, 1.4f * kS)) return;
            const float score = 6.0f * n.y - 0.9f * (std::fabs(hIn - 1.7f) + std::fabs(hOut + 0.9f));
            if (score > bestScore) {
                bestScore = score;
                bx = x;
                bz = z;
            }
        });
        if (bestScore > -1e29f) {
            hasBridge = true;
            bridgeX = bx;
            bridgeZ = bz;
            const float len = std::sqrt(bx * bx + bz * bz);
            bridgeYaw = std::atan2(-(bz / len), bx / len);  // local +x → 径向朝外
            const float baseY = std::max(terrain.HeightAt(bx, bz), 0.0f) - 0.46f;
            PropInstance inst{};
            inst.position = XMFLOAT3(bx, baseY, bz);
            inst.yaw = bridgeYaw;
            inst.scale = 1.6f;
            inst.bob = 0.0f;
            inst.sway = 0.0f;
            inst.tint = rng.Unit();
            inst.outline = 1.0f;
            AddInstance(static_cast<uint32_t>(iBridge), inst);
            anchors.push_back({bx, bz, 5.0f * kS});
        }
    }

    // ── 8) 芦苇 ×4：水线附近的浅滩（沿随机方位向外走到水线） ──
    if (iReeds >= 0) {
        int placed = 0;
        for (int attempt = 0; attempt < 200 && placed < 4; ++attempt) {
            const float ang = rng.Range(0.0f, 2.0f * kPi);
            const float dx = std::cos(ang), dz = std::sin(ang);
            // 从岛内向外走到水线附近
            float x = 0.0f, z = 0.0f, h = 0.0f;
            bool found = false;
            for (float rad = 30.0f; rad <= 172.0f; rad += 1.0f) {
                x = dx * rad;
                z = dz * rad;
                h = terrain.HeightAt(x, z);
                if (h < 0.12f) {
                    found = (h >= -0.28f);
                    break;
                }
            }
            if (!found) continue;
            if (!freeOfAnchors(x, z, 2.4f)) continue;
            if (hasBridge && Dist2D(x, z, bridgeX, bridgeZ) < 5.5f) continue;
            const float scale = rng.Range(1.25f, 1.85f);
            placeAt(iReeds, x, z, rng.Range(0.0f, 2.0f * kPi), scale, 0.07f, 0.0f, 0.28f, 0.0f, 0.0f, 0.0f);
            anchors.push_back({x, z, 1.8f});
            ++placed;
        }
    }

    // ── 9) 小帆船：近岸浅水，船头朝外海 ──
    // B-03：excludeBoat=true 时跳过（船改由路线 A 驾船系统动态摆放）；仍计算 boatX/boatZ 供日志
    float boatX = 0.0f, boatZ = 0.0f;   // 供日志回填 island_XX.ini 的码头/出生点（B-01）
    if (!excludeBoat && iBoat >= 0) {
        float bestScore = -1e30f;
        float bx = 0.0f, bz = 0.0f;
        ScanGrid(terrain, 172.0f, 1.2f, [&](float x, float z, float h, const XMFLOAT3& n, const XMFLOAT4& sp) {
            (void)n;
            (void)sp;
            if (h < -1.6f || h > -0.45f) return;
            // 要求 9m 内有岸（h > 1.0），避免船跑到远海
            float nearLand = -10.0f;
            for (int k = 0; k < 8; ++k) {
                const float a = 2.0f * kPi * k / 8.0f;
                nearLand = std::max(nearLand, terrain.HeightAt(x + std::cos(a) * 9.0f, z + std::sin(a) * 9.0f));
            }
            if (nearLand < 1.0f) return;
            if (hasBridge && Dist2D(x, z, bridgeX, bridgeZ) < 11.0f) return;
            const float score = -std::fabs(h + 0.85f) * 3.0f + 0.5f * nearLand + rng.Unit() * 0.6f;
            if (score > bestScore) {
                bestScore = score;
                bx = x;
                bz = z;
            }
        });
        if (bestScore > -1e29f) {
            boatX = bx;
            boatZ = bz;
            const float len = std::sqrt(bx * bx + bz * bz);
            const float yaw = std::atan2(-(bz / len), bx / len);  // 船首朝外海
            PropInstance inst{};
            inst.position = XMFLOAT3(bx, -0.36f, bz);
            inst.yaw = yaw;
            inst.scale = 1.55f;
            inst.bob = 1.0f;
            inst.sway = 0.0f;
            inst.tint = 0.5f;
            inst.outline = 1.0f;
            AddInstance(static_cast<uint32_t>(iBoat), inst);
            ++m_boatCount;
        }
    }

    // ── 统计 ──
    uint32_t instTotal = 0;
    for (MeshData& m : m_meshes) {
        const uint32_t n = static_cast<uint32_t>(m.instances.size());
        instTotal += n;
        m_triangleCount += m.info.triangleCount * n;
        for (const PropInstance& inst : m.instances) {
            if (inst.outline > 0.0f) {
                m.info.outlineUsed = true;
                m_outlineTris += m.info.triangleCount;
            }
        }
    }
    LogInfo("道具摆放完成：%u 实例 / %u 三角（描边 +%u），接触阴影 %u 块 / %u 三角", instTotal, m_triangleCount,
            m_outlineTris, m_contactCount, static_cast<uint32_t>(m_contactIndices.size() / 3));
    m_contactIndexCount = static_cast<uint32_t>(m_contactIndices.size());
    // 落点坐标同时用于回填 assets/islands/island_XX.ini 的 summit/dock（B-01），改摆位后需同步
    LogInfo("道具落点：鸟居 %s(%.1f, %.1f)  水井 %s(%.1f, %.1f)  木桥 %s(%.1f, %.1f)  小船 %u(%.1f, %.1f)  长椅 %d",
            hasTorii ? "Y" : "N", toriiX, toriiZ, hasWell ? "Y" : "N", wellX, wellZ, hasBridge ? "Y" : "N",
            bridgeX, bridgeZ, m_boatCount, boatX, boatZ, benchCount);
}

// ─────────────────────────────────────────────────────────────
// GPU 资源
// ─────────────────────────────────────────────────────────────
void Props::CreateBuffer(ID3D12Device* device, Uploader& uploader, const void* data, uint64_t bytes,
                         D3D12_RESOURCE_STATES finalState, ComPtr<ID3D12Resource>& out) {
    const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
    const D3D12_RESOURCE_DESC desc = BufferDesc(bytes);
    SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
                                             nullptr, IID_PPV_ARGS(&out)),
             "CreateCommittedResource(PropBuffer)");
    uploader.UploadBuffer(out.Get(), data, bytes, 0, finalState);
}

// P1.5 H-04：主角逐帧顶点动画文件 assets/hero.sihero（tools/bake_hero.py 烘焙）
//   头部/段表布局与 bake_hero.py 的写出一一对应：magic + 6 个 u32 + 保留到 64 B，
//   然后 Clip[clipCount]（44 B/条）、bboxMin/Max、索引、顶点色、extra、逐帧 pos/nrm/snrm。
namespace {

constexpr char kHeroMagic[8] = {'S', 'I', 'H', 'E', 'R', 'O', '1', '\n'};

struct HeroFileHeader {
    char magic[8];
    uint32_t version;
    uint32_t vertexCount;
    uint32_t indexCount;
    uint32_t frameCount;
    uint32_t clipCount;
    uint32_t flags;
};
static_assert(sizeof(HeroFileHeader) == 32, "hero.sihero 头部前 32 B 布局");
// 头部后面还有 32 B 保留区（对齐到 64 B），与 bake_hero.py 的 header += b"\\x00" * (64 - len) 对应
constexpr size_t kHeroHeaderBytes = 64;
static_assert(sizeof(HeroFileHeader) <= kHeroHeaderBytes, "头部超出预留区");

struct HeroFileClip {
    char name[24];
    uint32_t firstFrame;
    uint32_t frameCount;
    float fps;
    uint32_t loop;
    float duration;
};
static_assert(sizeof(HeroFileClip) == 44, "hero.sihero 段表项应为 44 B（bake_hero.py 同步）");

// 日志统一用窄字符串：printf 的 %ls 在 C locale 下无法把中文宽字符转出去（会整行变空）
std::string PathToUtf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    const int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 0) return std::string();
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), len, nullptr, nullptr);
    return out;
}

}  // namespace

bool Props::LoadHero(const std::wstring& path) {
    const std::string pathU8 = PathToUtf8(path);
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        LogWarn("主角资产缺失：%s（保留程序化 Q 版占位；bake_hero.py 可重烘）", pathU8.c_str());
        return false;
    }
    const std::streamoff total = in.tellg();
    in.seekg(0, std::ios::beg);
    std::vector<char> raw(static_cast<size_t>(total));
    if (!in.read(raw.data(), total)) {
        LogWarn("主角资产读取失败：%s", pathU8.c_str());
        return false;
    }
    in.close();

    if (raw.size() < kHeroHeaderBytes + 24) {
        LogWarn("主角资产过短：%s（%lld B）", pathU8.c_str(), static_cast<long long>(raw.size()));
        return false;
    }

    HeroFileHeader hdr{};
    std::memcpy(&hdr, raw.data(), sizeof(hdr));
    if (std::memcmp(hdr.magic, kHeroMagic, 8) != 0 || hdr.version != 1) {
        LogWarn("主角资产格式不符（magic/version）：%s", pathU8.c_str());
        return false;
    }

    const uint64_t expect = kHeroHeaderBytes +
                            static_cast<uint64_t>(hdr.clipCount) * sizeof(HeroFileClip) + 24 +
                            static_cast<uint64_t>(hdr.indexCount) * 4 + static_cast<uint64_t>(hdr.vertexCount) * 24 +
                            static_cast<uint64_t>(hdr.frameCount) * hdr.vertexCount * 36;
    if (raw.size() != expect) {
        LogWarn("主角资产长度不符：%s 实际 %lld B / 预期 %llu B", pathU8.c_str(),
                static_cast<long long>(raw.size()), static_cast<unsigned long long>(expect));
        return false;
    }
    if (hdr.vertexCount != kHeroVertexCount || hdr.frameCount != kHeroFrameCount) {
        LogWarn("主角资产与着色器常量不一致：v=%u（期望 %u）f=%u（期望 %u）——请同步 HeroAnim.h / HeroAnim.hlsl",
                hdr.vertexCount, kHeroVertexCount, hdr.frameCount, kHeroFrameCount);
        return false;
    }

    size_t off = kHeroHeaderBytes;
    std::vector<HeroFileClip> clips(hdr.clipCount);
    std::memcpy(clips.data(), raw.data() + off, clips.size() * sizeof(HeroFileClip));
    off += clips.size() * sizeof(HeroFileClip);

    XMFLOAT3 bmin{}, bmax{};
    float bb[6] = {};
    std::memcpy(bb, raw.data() + off, sizeof(bb));
    off += sizeof(bb);
    bmin = XMFLOAT3(bb[0], bb[1], bb[2]);
    bmax = XMFLOAT3(bb[3], bb[4], bb[5]);

    const uint32_t* indices = reinterpret_cast<const uint32_t*>(raw.data() + off);
    off += static_cast<size_t>(hdr.indexCount) * 4;

    const float* colorF = reinterpret_cast<const float*>(raw.data() + off);
    off += static_cast<size_t>(hdr.vertexCount) * 16;

    const float* extraF = reinterpret_cast<const float*>(raw.data() + off);
    off += static_cast<size_t>(hdr.vertexCount) * 8;

    // 逐帧三段（pos / nrm / snrm）本身在文件里就是连续的，直接整块留作 GPU StructuredBuffer
    const float* animF = reinterpret_cast<const float*>(raw.data() + off);
    const size_t animFloats = static_cast<size_t>(hdr.frameCount) * hdr.vertexCount * 3 * 3;
    m_heroAnim.assign(animF, animF + animFloats);
    m_heroVertexCount = hdr.vertexCount;
    m_heroFrameCount = hdr.frameCount;

    // ── 布局自检（P1.5 回归）：确认「块主序」布局与着色器寻址一致 ──
    //   kind * (F*N) + frame * N + vid；kind = 0 位置 / 1 着色法线 / 2 描边平滑法线
    //   法线段抽样必须是单位向量；位置段逐帧脚底 y 不该沉到地面以下（读到法线段就会塌到 -1 附近）
    {
        const size_t n = hdr.vertexCount;
        const size_t f = hdr.frameCount;
        const float* posBlock = animF;
        const float* nrmBlock = animF + f * n * 3;
        bool normalOk = true;
        for (size_t v = 0; v < n; v += 97) {
            const float* c = nrmBlock + v * 3;
            const float len = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
            if (len < 0.9f || len > 1.1f) {
                normalOk = false;
                break;
            }
        }
        float lowest = 1e9f;
        float highestMin = -1e9f;
        for (size_t fr = 0; fr < f; ++fr) {
            float frameMin = 1e9f;
            for (size_t v = 0; v < n; ++v) {
                const float y = posBlock[(fr * n + v) * 3 + 1];
                if (y < frameMin) frameMin = y;
            }
            if (frameMin < lowest) lowest = frameMin;
            if (frameMin > highestMin) highestMin = frameMin;
        }
        if (!normalOk || lowest < -0.35f) {
            LogWarn("主角动画表布局异常：法线块%s，逐帧最低点 %.3f m —— 着色器 HeroFetch 的寻址/块序可能不一致",
                    normalOk ? "正常" : "非单位向量", static_cast<double>(lowest));
        } else {
            LogInfo("主角动画表布局自检通过：块主序 3×%u×%u，逐帧最低点 %.3f ~ %.3f m", hdr.frameCount,
                    hdr.vertexCount, static_cast<double>(lowest), static_cast<double>(highestMin));
        }
    }

    // ── 替换（或新建）hero 网格：静态顶点缓冲只放第 0 帧，动画由 VS 查表覆盖 ──
    int idx = FindMesh("hero");
    if (idx < 0) {
        MeshData m{};
        m.info.name = "hero";
        m_meshes.push_back(std::move(m));
        idx = static_cast<int>(m_meshes.size()) - 1;
    }
    MeshData& mesh = m_meshes[static_cast<size_t>(idx)];
    mesh.verts.assign(hdr.vertexCount, PropVertex{});
    mesh.indices.assign(indices, indices + hdr.indexCount);
    for (uint32_t v = 0; v < hdr.vertexCount; ++v) {
        PropVertex& pv = mesh.verts[v];
        const float* rest = animF + v * 3;   // 第 0 帧位置
        const float* restN = animF + static_cast<size_t>(hdr.frameCount) * hdr.vertexCount * 3 + v * 3;
        pv.position = XMFLOAT3(rest[0], rest[1], rest[2]);
        pv.normal = XMFLOAT3(restN[0], restN[1], restN[2]);
        pv.color = XMFLOAT4(colorF[v * 4 + 0], colorF[v * 4 + 1], colorF[v * 4 + 2], colorF[v * 4 + 3]);
        pv.extra = XMFLOAT2(extraF[v * 2 + 0], extraF[v * 2 + 1]);
    }
    // 批次33：记下主角原始顶点色/扩展参数（集齐四灵珠后可逆切换「灵珠神装」外观）
    m_heroBaseColors.resize(mesh.verts.size());
    m_heroBaseExtras.resize(mesh.verts.size());
    for (size_t i = 0; i < mesh.verts.size(); ++i) {
        m_heroBaseColors[i] = mesh.verts[i].color;
        m_heroBaseExtras[i] = mesh.verts[i].extra;
    }
    m_heroOutfitOn = false;
    mesh.info.triangleCount = hdr.indexCount / 3;
    mesh.info.bboxMin = bmin;
    mesh.info.bboxMax = bmax;
    mesh.info.outlineUsed = true;
    mesh.info.heroAnim = true;   // 主通道/描边/阴影改用 Hero 入口（查逐帧动画表）

    if (mesh.instances.empty()) {
        PropInstance inst{};
        inst.position = XMFLOAT3(0.0f, 0.0f, 0.0f);
        inst.yaw = 0.0f;
        inst.scale = 0.0f;      // 隐藏待 UpdateHeroInstance 驱动
        inst.outline = 0.6f;    // 世界墨线宽 0.022×0.6 ≈ 1.32 cm（与旧占位一致）
        mesh.instances.push_back(inst);
    }
    mesh.instances[0].outline = 0.6f;
    mesh.info.instanceCount = 1;

    LogInfo("主角资产就绪：%s（%u v / %u tri / %u 帧 / %u 段，%.2f MB，高 %.2f m）", mesh.info.name.c_str(),
            hdr.vertexCount, hdr.indexCount / 3, hdr.frameCount, hdr.clipCount,
            static_cast<double>(raw.size()) / (1024.0 * 1024.0), static_cast<double>(bmax.y - bmin.y));
    for (uint32_t i = 0; i < hdr.clipCount && i < 8; ++i) {
        LogInfo("  段 %u：%-22s first=%-3u frames=%-3u loop=%u dur=%.3f", i, clips[i].name, clips[i].firstFrame,
                clips[i].frameCount, clips[i].loop, static_cast<double>(clips[i].duration));
    }
    return true;
}

void Props::CreateGpu(ID3D12Device* device, Uploader& uploader) {
    m_gpuReady = false;
    for (MeshData& m : m_meshes) {
        m.draw = PropDrawData{};
        if (m.instances.empty() || m.verts.empty() || m.indices.empty()) continue;

        const uint64_t vbBytes = static_cast<uint64_t>(m.verts.size()) * sizeof(PropVertex);
        const uint64_t ibBytes = static_cast<uint64_t>(m.indices.size()) * sizeof(uint32_t);
        const uint64_t instBytes = static_cast<uint64_t>(m.instances.size()) * sizeof(PropInstance);

        CreateBuffer(device, uploader, m.verts.data(), vbBytes, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, m.vb);
        CreateBuffer(device, uploader, m.indices.data(), ibBytes, D3D12_RESOURCE_STATE_INDEX_BUFFER, m.ib);
        CreateBuffer(device, uploader, m.instances.data(), instBytes, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER,
                     m.instVb);

        m.draw.meshVb.BufferLocation = m.vb->GetGPUVirtualAddress();
        m.draw.meshVb.SizeInBytes = static_cast<UINT>(vbBytes);
        m.draw.meshVb.StrideInBytes = sizeof(PropVertex);
        m.draw.meshIb.BufferLocation = m.ib->GetGPUVirtualAddress();
        m.draw.meshIb.SizeInBytes = static_cast<UINT>(ibBytes);
        m.draw.meshIb.Format = DXGI_FORMAT_R32_UINT;
        m.draw.instanceVb.BufferLocation = m.instVb->GetGPUVirtualAddress();
        m.draw.instanceVb.SizeInBytes = static_cast<UINT>(instBytes);
        m.draw.instanceVb.StrideInBytes = sizeof(PropInstance);
        m.draw.indexCount = static_cast<uint32_t>(m.indices.size());
        m.draw.instanceCount = static_cast<uint32_t>(m.instances.size());
    }

    m_contactVbView = D3D12_VERTEX_BUFFER_VIEW{};
    m_contactIbView = D3D12_INDEX_BUFFER_VIEW{};
    m_contactIndexCount = 0;
    if (!m_contactVerts.empty() && !m_contactIndices.empty()) {
        const uint64_t vbBytes = static_cast<uint64_t>(m_contactVerts.size()) * sizeof(ContactVertex);
        const uint64_t ibBytes = static_cast<uint64_t>(m_contactIndices.size()) * sizeof(uint32_t);
        CreateBuffer(device, uploader, m_contactVerts.data(), vbBytes, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER,
                     m_contactVb);
        CreateBuffer(device, uploader, m_contactIndices.data(), ibBytes, D3D12_RESOURCE_STATE_INDEX_BUFFER,
                     m_contactIb);
        m_contactVbView.BufferLocation = m_contactVb->GetGPUVirtualAddress();
        m_contactVbView.SizeInBytes = static_cast<UINT>(vbBytes);
        m_contactVbView.StrideInBytes = sizeof(ContactVertex);
        m_contactIbView.BufferLocation = m_contactIb->GetGPUVirtualAddress();
        m_contactIbView.SizeInBytes = static_cast<UINT>(ibBytes);
        m_contactIbView.Format = DXGI_FORMAT_R32_UINT;
        m_contactIndexCount = static_cast<uint32_t>(m_contactIndices.size());
    }

    // P4 V-31：主角脚下暗斑缓冲（3×3 顶点 + 固定 24 索引；顶点每帧按 PlayerPose 重写上传）
    m_heroContactVbView = D3D12_VERTEX_BUFFER_VIEW{};
    m_heroContactIbView = D3D12_INDEX_BUFFER_VIEW{};
    m_heroContactIndexCount = 0;
    {
        constexpr int N = 3;
        m_heroContactVerts.assign(static_cast<size_t>(N * N), ContactVertex{});
        std::vector<uint32_t> idx;
        idx.reserve(24);
        for (int iz = 0; iz < N - 1; ++iz) {
            for (int ix = 0; ix < N - 1; ++ix) {
                const uint32_t a = static_cast<uint32_t>(iz * N + ix);
                const uint32_t b = a + 1;
                const uint32_t c = a + static_cast<uint32_t>(N);
                const uint32_t d = c + 1;
                idx.push_back(a);
                idx.push_back(b);
                idx.push_back(c);
                idx.push_back(b);
                idx.push_back(d);
                idx.push_back(c);
            }
        }
        const uint64_t vbBytes = static_cast<uint64_t>(m_heroContactVerts.size()) * sizeof(ContactVertex);
        const uint64_t ibBytes = static_cast<uint64_t>(idx.size()) * sizeof(uint32_t);
        CreateBuffer(device, uploader, m_heroContactVerts.data(), vbBytes,
                     D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, m_heroContactVb);
        CreateBuffer(device, uploader, idx.data(), ibBytes, D3D12_RESOURCE_STATE_INDEX_BUFFER, m_heroContactIb);
        m_heroContactVbView.BufferLocation = m_heroContactVb->GetGPUVirtualAddress();
        m_heroContactVbView.SizeInBytes = static_cast<UINT>(vbBytes);
        m_heroContactVbView.StrideInBytes = sizeof(ContactVertex);
        m_heroContactIbView.BufferLocation = m_heroContactIb->GetGPUVirtualAddress();
        m_heroContactIbView.SizeInBytes = static_cast<UINT>(ibBytes);
        m_heroContactIbView.Format = DXGI_FORMAT_R32_UINT;
        m_heroContactIndexCount = static_cast<uint32_t>(idx.size());
    }

    // P1.5 H-04：主角逐帧动画缓冲（根 SRV 直绑，无描述符；设备丢失重建时也走这里恢复）
    if (!m_heroAnim.empty()) {
        const uint64_t animBytes = static_cast<uint64_t>(m_heroAnim.size()) * sizeof(float);
        CreateBuffer(device, uploader, m_heroAnim.data(), animBytes,
                     D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, m_heroAnimGpu);
        LogInfo("主角动画缓冲：%u 帧 × 3 段 × %u 顶点 = %.2f MB（根 SRV t3）", m_heroFrameCount,
                m_heroVertexCount, static_cast<double>(animBytes) / (1024.0 * 1024.0));
    }

    m_gpuReady = true;
    LogInfo("道具 GPU 缓冲就绪：%u 件网格 / %u 实例 / 接触阴影 %u 三角", MeshCount(), InstanceTotal(),
            m_contactIndexCount / 3);
}
void Props::DestroyGpu() {
    for (MeshData& m : m_meshes) {
        m.vb.Reset();
        m.ib.Reset();
        m.instVb.Reset();
        m.draw = PropDrawData{};
    }
    m_contactVb.Reset();
    m_contactIb.Reset();
    m_heroContactVb.Reset();   // V-31：主角脚下暗斑随设备重建重新上传（CPU 顶点保留）
    m_heroContactIb.Reset();
    m_heroContactVbView = D3D12_VERTEX_BUFFER_VIEW{};
    m_heroContactIbView = D3D12_INDEX_BUFFER_VIEW{};
    m_heroContactIndexCount = 0;
    m_heroAnimGpu.Reset();   // P1.5：动画缓冲随设备重建重新上传（CPU 侧 m_heroAnim 保留）
    m_contactVbView = D3D12_VERTEX_BUFFER_VIEW{};
    m_contactIbView = D3D12_INDEX_BUFFER_VIEW{};
    m_gpuReady = false;
}

}  // namespace si
