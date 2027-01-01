#include "scene/Vegetation.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>

#include "core/Log.h"
#include "core/Uploader.h"
#include "scene/Terrain.h"

using namespace DirectX;

namespace si {
namespace {

constexpr float kPi = 3.14159265358979323846f;

inline float Saturate(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }

float Smooth01(float t) {
    t = Saturate(t);
    return t * t * (3.0f - 2.0f * t);
}
float SmoothStep(float a, float b, float x) {
    if (b <= a) return x >= b ? 1.0f : 0.0f;
    return Smooth01((x - a) / (b - a));
}

// ── 与着色器 Noise.hlsl 同构的值噪声 / fBm（只用于网格顶点扰动与散布图案） ──
inline uint32_t Hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
inline float HashToUnit(uint32_t h) { return static_cast<float>(h >> 8) * (1.0f / 16777216.0f); }

float ValueNoise2(float x, float y, uint32_t seed) {
    const int ix = static_cast<int>(std::floor(x));
    const int iy = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(ix);
    const float fy = y - static_cast<float>(iy);
    auto corner = [&](int a, int b) {
        const uint32_t h = Hash32(static_cast<uint32_t>(a) * 374761393u + static_cast<uint32_t>(b) * 668265263u +
                                  seed * 2654435761u);
        return HashToUnit(h);
    };
    const float ux = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f);
    const float uy = fy * fy * fy * (fy * (fy * 6.0f - 15.0f) + 10.0f);
    const float a00 = corner(ix, iy);
    const float a10 = corner(ix + 1, iy);
    const float a01 = corner(ix, iy + 1);
    const float a11 = corner(ix + 1, iy + 1);
    const float top = a00 + (a10 - a00) * ux;
    const float bottom = a01 + (a11 - a01) * ux;
    return top + (bottom - top) * uy;
}

float Fbm2(float x, float y, int octaves, uint32_t seed) {
    float sum = 0.0f;
    float amp = 0.5f;
    float norm = 0.0f;
    float fx = x;
    float fy = y;
    for (int i = 0; i < octaves; ++i) {
        sum += ValueNoise2(fx, fy, seed + static_cast<uint32_t>(i) * 97u) * amp;
        norm += amp;
        fx = fx * 2.03f + 17.3f;
        fy = fy * 2.03f + 9.7f;
        amp *= 0.5f;
    }
    return sum / std::max(norm, 1e-5f);
}

// ── 小型向量工具（只为本文件服务） ──
struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    Vec3() = default;
    Vec3(float a, float b, float c) : x(a), y(b), z(c) {}
};
inline Vec3 operator+(const Vec3& a, const Vec3& b) { return Vec3(a.x + b.x, a.y + b.y, a.z + b.z); }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return Vec3(a.x - b.x, a.y - b.y, a.z - b.z); }
inline Vec3 operator*(const Vec3& a, float s) { return Vec3(a.x * s, a.y * s, a.z * s); }
inline Vec3 operator*(const Vec3& a, const Vec3& b) { return Vec3(a.x * b.x, a.y * b.y, a.z * b.z); }
inline float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return Vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
inline Vec3 Normalize(const Vec3& v) {
    const float len = std::sqrt(Dot(v, v));
    return len > 1e-6f ? v * (1.0f / len) : Vec3(0.0f, 1.0f, 0.0f);
}

// ── 单位球三角化：icosahedron，subdiv 0 = 20 面 / 1 = 80 面（非索引，逐面 3 顶点） ──
struct Tri { Vec3 a, b, c; };

std::vector<Tri> MakeIcosphere(int subdiv) {
    const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
    std::vector<Vec3> v = {
        Normalize(Vec3(-1, t, 0)),  Normalize(Vec3(1, t, 0)),   Normalize(Vec3(-1, -t, 0)),
        Normalize(Vec3(1, -t, 0)),  Normalize(Vec3(0, -1, t)),  Normalize(Vec3(0, 1, t)),
        Normalize(Vec3(0, -1, -t)), Normalize(Vec3(0, 1, -t)),  Normalize(Vec3(t, 0, -1)),
        Normalize(Vec3(t, 0, 1)),   Normalize(Vec3(-t, 0, -1)), Normalize(Vec3(-t, 0, 1)),
    };
    static const int f[20][3] = {{0, 11, 5}, {0, 5, 1},  {0, 1, 7},   {0, 7, 10}, {0, 10, 11}, {1, 5, 9},
                                {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},  {3, 9, 4},   {3, 4, 2},
                                {3, 2, 6},  {3, 6, 8},  {3, 8, 9},   {4, 9, 5},  {2, 4, 11},  {6, 2, 10},
                                {8, 6, 7},  {9, 8, 1}};

    std::vector<Tri> tris;
    tris.reserve(20 * static_cast<size_t>(subdiv == 0 ? 1 : 4));
    for (int i = 0; i < 20; ++i) {
        const Vec3 a = v[f[i][0]];
        const Vec3 b = v[f[i][1]];
        const Vec3 c = v[f[i][2]];
        if (subdiv <= 0) {
            tris.push_back({a, b, c});
        } else {
            const Vec3 ab = Normalize((a + b) * 0.5f);
            const Vec3 bc = Normalize((b + c) * 0.5f);
            const Vec3 ca = Normalize((c + a) * 0.5f);
            tris.push_back({a, ab, ca});
            tris.push_back({b, bc, ab});
            tris.push_back({c, ca, bc});
            tris.push_back({ab, bc, ca});
        }
    }
    return tris;
}

// 把一个噪声椭球（树冠/灌木的一团）展开成非索引三角形写进网格
struct BlobDesc {
    Vec3 center;
    Vec3 radii;
    float jitter = 0.20f;    // 径向扰动幅度
    float rampRow = 6.0f;    // Ramp 行号（树冠/灌木 = 6）
    float windDiv = 7.6f;    // uv.x = y / windDiv（整株高度）
    float gradMinY = 2.6f;   // Ramp 渐变下界
    float gradMaxY = 7.6f;   // Ramp 渐变上界
    float shadeBottom = 0.80f;
    float shadeTop = 1.02f;
    uint32_t seed = 1u;
};

void EmitBlob(std::vector<VegVertex>& verts, std::vector<uint32_t>& indices, int subdiv, const BlobDesc& b) {
    const std::vector<Tri> tris = MakeIcosphere(subdiv);

    auto emitCorner = [&](const Vec3& d) {
        // 两层低频噪声把球面推成"云朵状"团块，保持整体圆润
        const float n1 = Fbm2(d.x * 1.7f + 11.3f, d.z * 1.7f + d.y * 1.1f + 4.7f, 2, b.seed + 7u) - 0.5f;
        const float lum = 1.0f + b.jitter * n1 * 2.0f;
        const Vec3 p = b.center + Vec3(d.x * b.radii.x, d.y * b.radii.y, d.z * b.radii.z) * lum;
        const Vec3 n = Normalize(Vec3(d.x / std::max(b.radii.x, 1e-3f), d.y / std::max(b.radii.y, 1e-3f),
                                      d.z / std::max(b.radii.z, 1e-3f)));
        const float tGrad = Saturate((p.y - b.gradMinY) / std::max(b.gradMaxY - b.gradMinY, 1e-3f));
        const float shade = Lerp(b.shadeBottom, b.shadeTop, tGrad);

        VegVertex v{};
        v.position = XMFLOAT3(p.x, p.y, p.z);
        v.normal = XMFLOAT3(n.x, n.y, n.z);
        v.color = XMFLOAT4(shade, shade, shade, b.rampRow);
        v.uv = XMFLOAT2(Saturate(p.y / std::max(b.windDiv, 1e-3f)), tGrad);
        verts.push_back(v);
    };

    for (const Tri& tri : tris) {
        const uint32_t base = static_cast<uint32_t>(verts.size());
        emitCorner(tri.a);
        emitCorner(tri.b);
        emitCorner(tri.c);
        indices.push_back(base + 0);
        indices.push_back(base + 1);
        indices.push_back(base + 2);
    }
}

// 树干：7 边锥柱，4 圈（根部外扩 + 轻微弯曲），Ramp 行 7
void EmitTrunk(std::vector<VegVertex>& verts, std::vector<uint32_t>& indices, float treeHeight) {
    constexpr int kSides = 7;
    constexpr int kRings = 4;
    const float ringY[kRings] = {0.0f, 0.55f, 1.95f, 3.45f};
    const float ringR[kRings] = {0.46f, 0.32f, 0.25f, 0.19f};
    const float bendX = 0.22f;
    const float bendZ = -0.10f;

    const uint32_t base = static_cast<uint32_t>(verts.size());
    for (int r = 0; r < kRings; ++r) {
        const float y = ringY[r];
        const float tBend = y / 3.45f;
        const float cx = bendX * tBend * tBend;
        const float cz = bendZ * tBend * tBend;
        for (int s = 0; s < kSides; ++s) {
            const float a = static_cast<float>(s) * (2.0f * kPi / static_cast<float>(kSides));
            const float ca = std::cos(a);
            const float sa = std::sin(a);
            VegVertex v{};
            v.position = XMFLOAT3(cx + ca * ringR[r], y, cz + sa * ringR[r]);
            const Vec3 n = Normalize(Vec3(ca, 0.34f, sa));  // 略向上倾，受光更柔和
            v.normal = XMFLOAT3(n.x, n.y, n.z);
            const float shade = Lerp(0.84f, 1.0f, tBend) * (r == 0 ? 0.92f : 1.0f);
            v.color = XMFLOAT4(shade, shade, shade, 7.0f);  // Ramp 行 7 = 树皮
            v.uv = XMFLOAT2(Saturate(y / treeHeight), tBend);
            verts.push_back(v);
        }
    }
    for (int r = 0; r < kRings - 1; ++r) {
        for (int s = 0; s < kSides; ++s) {
            const uint32_t a = base + static_cast<uint32_t>(r * kSides + s);
            const uint32_t b = base + static_cast<uint32_t>(r * kSides + (s + 1) % kSides);
            const uint32_t c = base + static_cast<uint32_t>((r + 1) * kSides + (s + 1) % kSides);
            const uint32_t d = base + static_cast<uint32_t>((r + 1) * kSides + s);
            indices.push_back(a);
            indices.push_back(b);
            indices.push_back(c);
            indices.push_back(a);
            indices.push_back(c);
            indices.push_back(d);
        }
    }
}

void BuildTree(std::vector<VegVertex>& verts, std::vector<uint32_t>& indices, uint32_t seed) {
    constexpr float kTreeH = 7.6f;
    EmitTrunk(verts, indices, kTreeH);

    // 树冠：4 团噪声椭球（顶部高、两侧低），共 4×80 = 320 tri
    struct Blob { float cx, cy, cz, rx, ry, rz, jitter; };
    const Blob blobs[4] = {
        {0.00f, 4.55f, 0.00f, 2.20f, 1.95f, 2.20f, 0.20f},   // 主体
        {0.75f, 6.15f, -0.35f, 1.55f, 1.40f, 1.55f, 0.20f},  // 顶部
        {-1.45f, 4.15f, 0.55f, 1.45f, 1.30f, 1.45f, 0.22f},  // 左后
        {1.30f, 3.95f, -0.85f, 1.35f, 1.20f, 1.35f, 0.22f},  // 右前
    };
    for (int i = 0; i < 4; ++i) {
        BlobDesc b{};
        b.center = Vec3(blobs[i].cx, blobs[i].cy, blobs[i].cz);
        b.radii = Vec3(blobs[i].rx, blobs[i].ry, blobs[i].rz);
        b.jitter = blobs[i].jitter;
        b.rampRow = 6.0f;  // Ramp 行 6 = 树冠（底青绿 → 顶亮黄绿）
        b.windDiv = kTreeH;
        b.gradMinY = 2.6f;
        b.gradMaxY = 7.6f;
        b.shadeBottom = 0.78f;
        b.shadeTop = 1.02f;
        b.seed = seed + static_cast<uint32_t>(i) * 131u;
        EmitBlob(verts, indices, 1, b);
    }
}

void BuildBush(std::vector<VegVertex>& verts, std::vector<uint32_t>& indices, uint32_t seed) {
    // 主体 80 tri + 侧团 20 tri
    {
        BlobDesc b{};
        b.center = Vec3(0.0f, 0.52f, 0.0f);
        b.radii = Vec3(1.02f, 0.74f, 0.98f);
        b.jitter = 0.26f;
        b.rampRow = 6.0f;
        b.windDiv = 1.35f;
        b.gradMinY = 0.0f;
        b.gradMaxY = 1.35f;
        b.shadeBottom = 0.80f;
        b.shadeTop = 1.02f;
        b.seed = seed + 17u;
        EmitBlob(verts, indices, 1, b);
    }
    {
        BlobDesc b{};
        b.center = Vec3(0.62f, 0.42f, 0.36f);
        b.radii = Vec3(0.62f, 0.52f, 0.60f);
        b.jitter = 0.24f;
        b.rampRow = 6.0f;
        b.windDiv = 1.35f;
        b.gradMinY = 0.0f;
        b.gradMaxY = 1.35f;
        b.shadeBottom = 0.80f;
        b.shadeTop = 1.02f;
        b.seed = seed + 53u;
        EmitBlob(verts, indices, 0, b);
    }
}

void BuildGrass(std::vector<VegVertex>& verts, std::vector<uint32_t>& indices, uint32_t seed) {
    // 每簇 3 片扇叶，每片 1 个梯形 quad = 2 tri，共 6 tri / 12 顶点
    struct Blade { float angleDeg, height, lean, widthBase, widthTop, shadeTop; };
    const Blade blades[3] = {
        {20.0f, 0.54f, 0.14f, 0.055f, 0.016f, 1.00f},
        {140.0f, 0.45f, 0.18f, 0.050f, 0.014f, 0.92f},
        {260.0f, 0.60f, 0.12f, 0.050f, 0.015f, 1.04f},
    };
    for (int i = 0; i < 3; ++i) {
        const Blade& bl = blades[i];
        const float a = bl.angleDeg * kPi / 180.0f;
        const Vec3 dir(std::cos(a), 0.0f, std::sin(a));   // 叶片朝向（外倾方向）
        const Vec3 tangent(-std::sin(a), 0.0f, std::cos(a));  // 叶片宽度方向
        const Vec3 n = Normalize(Vec3(dir.x * 0.32f, 0.92f, dir.z * 0.32f));  // 向上偏置法线：双面受光一致

        const Vec3 baseL = tangent * (-bl.widthBase);
        const Vec3 baseR = tangent * bl.widthBase;
        const Vec3 tipC = dir * bl.lean + Vec3(0.0f, bl.height, 0.0f);
        const Vec3 topL = tipC - tangent * bl.widthTop;
        const Vec3 topR = tipC + tangent * bl.widthTop;

        const uint32_t base = static_cast<uint32_t>(verts.size());
        auto push = [&](const Vec3& p, float v, float shade) {
            VegVertex vv{};
            vv.position = XMFLOAT3(p.x, p.y, p.z);
            vv.normal = XMFLOAT3(n.x, n.y, n.z);
            vv.color = XMFLOAT4(shade, shade, shade, 2.0f);  // Ramp 行 2 = 草地纵向渐变
            vv.uv = XMFLOAT2(v, v);                           // uv.x 风权重 = 高度；uv.y Ramp 渐变
            verts.push_back(vv);
        };
        push(baseL, 0.0f, 0.72f);
        push(baseR, 0.0f, 0.72f);
        push(topR, 1.0f, bl.shadeTop);
        push(topL, 1.0f, bl.shadeTop);

        indices.push_back(base + 0);
        indices.push_back(base + 1);
        indices.push_back(base + 2);
        indices.push_back(base + 0);
        indices.push_back(base + 2);
        indices.push_back(base + 3);
    }
    (void)seed;
}

void BuildRock(std::vector<VegVertex>& verts, std::vector<uint32_t>& indices, uint32_t seed) {
    // 低模岩石：icosahedron 细分 1（80 面），径向扰动 + 逐面平面法线（平直棱面 → 风格化块面）。
    // 注意：扰动必须只依赖单位方向 d（共享角点才能得到同一位置，网格水密）；
    // 旧版给三个角传了不同 cornerSeed，相邻面各自位移 → 面片被撕开成碎块。
    const std::vector<Tri> tris = MakeIcosphere(1);
    const Vec3 radii(1.0f, 0.72f, 0.88f);

    auto deform = [&](const Vec3& d) {
        const float n1 = Fbm2(d.x * 1.7f + 3.1f, d.z * 1.7f + d.y * 1.1f + 8.7f, 2, seed) - 0.5f;
        const float n2 = Fbm2(d.x * 3.9f + 21.4f, d.z * 3.9f - d.y * 2.6f + 5.3f, 2, seed + 97u) - 0.5f;
        const float lum = 1.0f + 0.44f * n1 + 0.12f * n2;
        const Vec3 p = d * lum;
        Vec3 q(p.x * radii.x, p.y * radii.y + 0.06f, p.z * radii.z);
        q.y = std::max(q.y, -0.42f);  // 压平底部：落地更稳，不露尖角
        return q;
    };

    for (size_t fi = 0; fi < tris.size(); ++fi) {
        const Tri& t = tris[fi];
        const Vec3 p0 = deform(t.a);
        const Vec3 p1 = deform(t.b);
        const Vec3 p2 = deform(t.c);
        const Vec3 centroid = (p0 + p1 + p2) * (1.0f / 3.0f);
        Vec3 n = Normalize(Cross(p1 - p0, p2 - p0));
        if (Dot(n, centroid - Vec3(0.0f, 0.06f, 0.0f)) < 0.0f) n = n * -1.0f;  // 保证朝外
        const float b = 0.84f + 0.18f * HashToUnit(Hash32(static_cast<uint32_t>(fi) * 2654435761u + seed));

        const uint32_t base = static_cast<uint32_t>(verts.size());
        auto push = [&](const Vec3& p) {
            VegVertex v{};
            v.position = XMFLOAT3(p.x, p.y, p.z);
            v.normal = XMFLOAT3(n.x, n.y, n.z);
            v.color = XMFLOAT4(b, b, b, 4.0f);  // Ramp 行 4 = 岩石
            v.uv = XMFLOAT2(0.0f, 0.62f);
            verts.push_back(v);
        };
        push(p0);
        push(p1);
        push(p2);
        indices.push_back(base + 0);
        indices.push_back(base + 1);
        indices.push_back(base + 2);
    }
}

// ── 散布用确定性随机数（xorshift32） ──
struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed ? seed : 1u) {}
    uint32_t Next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    float Unit() { return static_cast<float>(Next() >> 8) * (1.0f / 16777216.0f); }
    float Range(float a, float b) { return a + (b - a) * Unit(); }
};

// 超过上限时按均匀随机剔除（保持空间分布不偏）
void ThinTo(std::vector<VegetationInstance>& v, size_t cap, Rng& rng) {
    while (v.size() > cap) {
        const size_t i = static_cast<size_t>(rng.Unit() * static_cast<float>(v.size()));
        v[std::min(i, v.size() - 1)] = v.back();
        v.pop_back();
    }
}

}  // namespace

// ─────────────────────────────────────────────────────────────
// CPU 生成：网格 + 散布
// ─────────────────────────────────────────────────────────────
void Vegetation::Generate(const Terrain& terrain, uint32_t seed,
                          const std::vector<XMFLOAT2>& clearings) {
    const auto begin = std::chrono::high_resolution_clock::now();

    for (uint32_t k = 0; k < kKindCount; ++k) {
        m_meshVerts[k].clear();
        m_meshIndices[k].clear();
        m_instances[k].clear();
    }

    BuildTree(m_meshVerts[0], m_meshIndices[0], seed + 101u);
    BuildBush(m_meshVerts[1], m_meshIndices[1], seed + 211u);
    BuildGrass(m_meshVerts[2], m_meshIndices[2], seed + 307u);
    BuildRock(m_meshVerts[3], m_meshIndices[3], seed + 401u);

    Scatter(terrain, seed, clearings);

    m_triangleCount = 0;
    for (uint32_t k = 0; k < kKindCount; ++k) {
        const uint32_t trisPerInstance = static_cast<uint32_t>(m_meshIndices[k].size() / 3);
        m_triangleCount += trisPerInstance * static_cast<uint32_t>(m_instances[k].size());
    }

    const auto end = std::chrono::high_resolution_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(end - begin).count();
    LogInfo("植被生成完成: 树 %zu / 灌木 %zu / 草簇 %zu / 岩石 %zu, 合计 %u 三角（实例化）, 耗时 %.0f ms",
            m_instances[0].size(), m_instances[1].size(), m_instances[2].size(), m_instances[3].size(),
            m_triangleCount, ms);
    LogInfo("植被单株网格: 树 %u tri / 灌木 %u tri / 草簇 %u tri / 岩石 %u tri",
            static_cast<unsigned>(m_meshIndices[0].size() / 3), static_cast<unsigned>(m_meshIndices[1].size() / 3),
            static_cast<unsigned>(m_meshIndices[2].size() / 3), static_cast<unsigned>(m_meshIndices[3].size() / 3));
}

void Vegetation::Scatter(const Terrain& terrain, uint32_t seed, const std::vector<XMFLOAT2>& clearings) {
    Rng rng(seed * 2654435761u + 0x9e3779b9u);
    const float half = 182.0f;
    // 存档灯等关键点周围保持通透（树冠 6 m 内清空，避免灯被树挡住）
    auto inClearing = [&](float x, float z, float r) {
        for (const XMFLOAT2& c : clearings) {
            const float dx = x - c.x, dz = z - c.y;
            if (dx * dx + dz * dz < r * r) return true;
        }
        return false;
    };

    // ── 阔叶树：中海拔草地、缓坡、成片聚集 ──
    {
        const float spacing = 6.8f;
        for (float gz = -half; gz <= half; gz += spacing) {
            for (float gx = -half; gx <= half; gx += spacing) {
                const float x = gx + (rng.Unit() - 0.5f) * spacing * 0.85f;
                const float z = gz + (rng.Unit() - 0.5f) * spacing * 0.85f;
                const float r = rng.Unit();
                const float h = terrain.HeightAt(x, z);
                if (h < 3.4f || h > 33.0f) continue;
                if (terrain.TrailWeightAt(x, z) > 0.05f) continue;   // 路面中间不长树
                if (inClearing(x, z, 6.0f)) continue;                // 存档灯周围 6 m 清空树冠，保证看得见
                const XMFLOAT3 n = terrain.NormalAt(x, z);
                if (n.y < 0.86f) continue;
                const XMFLOAT4 sp = terrain.SplatAt(x, z);
                if (sp.z < 0.45f) continue;
                // 低频聚落噪声：成片成林，而不是均匀撒点
                const float grove = Fbm2(x * 0.014f, z * 0.014f, 3, seed + 71u);
                const float dens = SmoothStep(0.44f, 0.62f, grove);
                if (r > 0.10f + 0.55f * dens) continue;

                VegetationInstance inst{};
                inst.position = XMFLOAT3(x, h - 0.12f, z);  // 略埋根，避免斜坡露底
                inst.yaw = rng.Unit() * 2.0f * kPi;
                float s = rng.Range(0.78f, 1.30f);
                if (rng.Unit() < 0.10f) s += 0.22f;
                inst.scale = s;
                inst.swayPhase = rng.Unit() * 2.0f * kPi;
                inst.tint = rng.Unit();
                inst.kind = 0.0f;
                inst.wind = XMFLOAT4(0.42f, 0.0f, 0.0f, 0.0f);
                m_instances[0].push_back(inst);
            }
        }
        ThinTo(m_instances[0], 220, rng);
    }

    // ── 灌木：林缘/草坡，比树更宽松的地形条件 ──
    {
        const float spacing = 6.4f;
        for (float gz = -half; gz <= half; gz += spacing) {
            for (float gx = -half; gx <= half; gx += spacing) {
                const float x = gx + (rng.Unit() - 0.5f) * spacing * 0.9f;
                const float z = gz + (rng.Unit() - 0.5f) * spacing * 0.9f;
                const float r = rng.Unit();
                const float h = terrain.HeightAt(x, z);
                if (h < 2.6f || h > 36.0f) continue;
                if (terrain.TrailWeightAt(x, z) > 0.05f) continue;   // 路面中间不长灌木
                if (inClearing(x, z, 2.8f)) continue;                // 存档灯旁不留灌木
                const XMFLOAT3 n = terrain.NormalAt(x, z);
                if (n.y < 0.80f) continue;
                const XMFLOAT4 sp = terrain.SplatAt(x, z);
                if (sp.z < 0.35f) continue;
                const float clump = Fbm2(x * 0.030f, z * 0.030f, 3, seed + 83u);
                if (r > 0.05f + 0.30f * SmoothStep(0.40f, 0.66f, clump)) continue;

                VegetationInstance inst{};
                inst.position = XMFLOAT3(x, h - 0.08f, z);
                inst.yaw = rng.Unit() * 2.0f * kPi;
                inst.scale = rng.Range(0.62f, 1.25f);
                inst.swayPhase = rng.Unit() * 2.0f * kPi;
                inst.tint = rng.Unit();
                inst.kind = 1.0f;
                inst.wind = XMFLOAT4(0.10f, 0.0f, 0.0f, 0.0f);
                m_instances[1].push_back(inst);
            }
        }
        ThinTo(m_instances[1], 220, rng);
    }

    // ── 岩石：沙滩/岩坡/高海拔更密，草地上零星点缀 ──
    {
        const float spacing = 8.2f;
        for (float gz = -half; gz <= half; gz += spacing) {
            for (float gx = -half; gx <= half; gx += spacing) {
                const float x = gx + (rng.Unit() - 0.5f) * spacing * 0.9f;
                const float z = gz + (rng.Unit() - 0.5f) * spacing * 0.9f;
                const float r = rng.Unit();
                const float h = terrain.HeightAt(x, z);
                if (h < -2.2f || h > 44.0f) continue;
                if (terrain.TrailWeightAt(x, z) > 0.05f) continue;   // 路中间不摆碎石
                if (inClearing(x, z, 2.6f)) continue;                // 存档灯旁不摆大石
                const XMFLOAT3 n = terrain.NormalAt(x, z);
                const XMFLOAT4 sp = terrain.SplatAt(x, z);
                float prob = 0.025f;
                if (sp.x > 0.28f) prob += 0.30f;        // 岩石权重高
                if (sp.y > 0.30f) prob += 0.18f;        // 沙滩
                if (n.y < 0.84f) prob += 0.20f;         // 陡坡
                if (h > 30.0f) prob += 0.16f;           // 高海拔
                if (h < 1.8f) prob += 0.10f;            // 水线附近
                if (r > prob) continue;

                VegetationInstance inst{};
                const float s = (rng.Unit() < 0.12f) ? rng.Range(1.5f, 2.6f) : rng.Range(0.55f, 1.35f);
                inst.position = XMFLOAT3(x, h - 0.10f * s, z);  // 按体积略下沉，约露出上半
                inst.yaw = rng.Unit() * 2.0f * kPi;
                inst.scale = s;
                inst.swayPhase = 0.0f;
                inst.tint = rng.Unit();
                inst.kind = 3.0f;
                inst.wind = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
                m_instances[3].push_back(inst);
            }
        }
        ThinTo(m_instances[3], 220, rng);
    }

    // ── 草簇：中低海拔草甸，成团分布，密度 0.05 左右的丛生噪声打散 ──
    {
        const float spacing = 0.95f;
        for (float gz = -half; gz <= half; gz += spacing) {
            for (float gx = -half; gx <= half; gx += spacing) {
                const float x = gx + (rng.Unit() - 0.5f) * spacing * 0.95f;
                const float z = gz + (rng.Unit() - 0.5f) * spacing * 0.95f;
                const float r = rng.Unit();
                const float h = terrain.HeightAt(x, z);
                if (h < 2.9f || h > 30.0f) continue;
                if (terrain.TrailWeightAt(x, z) > 0.05f) continue;   // 路中间不长草簇
                if (inClearing(x, z, 1.8f)) continue;                // 存档灯脚边留空，轮廓清晰
                const XMFLOAT4 sp = terrain.SplatAt(x, z);
                if (sp.z < 0.50f) continue;
                const XMFLOAT3 n = terrain.NormalAt(x, z);
                if (n.y < 0.86f) continue;
                const float clump = Fbm2(x * 0.045f, z * 0.045f, 2, seed + 91u);
                if (r > 0.50f + 0.48f * clump) continue;

                VegetationInstance inst{};
                inst.position = XMFLOAT3(x, h - 0.02f, z);
                inst.yaw = rng.Unit() * 2.0f * kPi;
                inst.scale = rng.Range(0.70f, 1.35f);
                inst.swayPhase = rng.Unit() * 2.0f * kPi;
                inst.tint = rng.Unit();
                inst.kind = 2.0f;
                inst.wind = XMFLOAT4(0.20f, 0.0f, 0.0f, 0.0f);
                m_instances[2].push_back(inst);
            }
        }
        ThinTo(m_instances[2], 20000, rng);
    }
}

// ─────────────────────────────────────────────────────────────
// GPU 资源（设备丢失后可单独重建）
// ─────────────────────────────────────────────────────────────
void Vegetation::CreateBuffer(ID3D12Device* device, Uploader& uploader, const void* data, uint64_t bytes,
                              D3D12_RESOURCE_STATES finalState, ComPtr<ID3D12Resource>& out) {
    const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
    const D3D12_RESOURCE_DESC desc = BufferDesc(bytes);
    SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
                                             nullptr, IID_PPV_ARGS(&out)),
             "CreateCommittedResource(VegetationBuffer)");
    uploader.UploadBuffer(out.Get(), data, bytes, 0, finalState);
}

void Vegetation::CreateGpu(ID3D12Device* device, Uploader& uploader) {
    m_triangleCount = 0;
    for (uint32_t k = 0; k < kKindCount; ++k) {
        m_draws[k] = VegDrawData{};
        const uint64_t vbBytes = static_cast<uint64_t>(m_meshVerts[k].size()) * sizeof(VegVertex);
        const uint64_t ibBytes = static_cast<uint64_t>(m_meshIndices[k].size()) * sizeof(uint32_t);
        const uint64_t instBytes = static_cast<uint64_t>(m_instances[k].size()) * sizeof(VegetationInstance);
        if (vbBytes == 0 || ibBytes == 0) continue;

        CreateBuffer(device, uploader, m_meshVerts[k].data(), vbBytes,
                     D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, m_meshVb[k]);
        CreateBuffer(device, uploader, m_meshIndices[k].data(), ibBytes, D3D12_RESOURCE_STATE_INDEX_BUFFER,
                     m_meshIb[k]);

        VegDrawData& d = m_draws[k];
        d.meshVb.BufferLocation = m_meshVb[k]->GetGPUVirtualAddress();
        d.meshVb.SizeInBytes = static_cast<UINT>(vbBytes);
        d.meshVb.StrideInBytes = sizeof(VegVertex);
        d.meshIb.BufferLocation = m_meshIb[k]->GetGPUVirtualAddress();
        d.meshIb.SizeInBytes = static_cast<UINT>(ibBytes);
        d.meshIb.Format = DXGI_FORMAT_R32_UINT;
        d.indexCount = static_cast<uint32_t>(m_meshIndices[k].size());

        if (instBytes > 0) {
            CreateBuffer(device, uploader, m_instances[k].data(), instBytes,
                         D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, m_instanceVb[k]);
            d.instanceVb.BufferLocation = m_instanceVb[k]->GetGPUVirtualAddress();
            d.instanceVb.SizeInBytes = static_cast<UINT>(instBytes);
            d.instanceVb.StrideInBytes = sizeof(VegetationInstance);
            d.instanceCount = static_cast<uint32_t>(m_instances[k].size());
        }
        m_triangleCount += (d.indexCount / 3) * d.instanceCount;
    }
    m_gpuReady = true;
    LogInfo("植被 GPU 资源就绪: 树 %u×%u tri, 灌木 %u×%u tri, 草簇 %u×%u tri, 岩石 %u×%u tri, 实例缓冲 %.2f MB",
            m_draws[0].instanceCount, m_draws[0].indexCount / 3, m_draws[1].instanceCount, m_draws[1].indexCount / 3,
            m_draws[2].instanceCount, m_draws[2].indexCount / 3, m_draws[3].instanceCount, m_draws[3].indexCount / 3,
            static_cast<double>(m_instances[0].size() + m_instances[1].size() + m_instances[2].size() +
                                m_instances[3].size()) *
                sizeof(VegetationInstance) / (1024.0 * 1024.0));
}

void Vegetation::DestroyGpu() {
    for (uint32_t k = 0; k < kKindCount; ++k) {
        m_instanceVb[k].Reset();
        m_meshIb[k].Reset();
        m_meshVb[k].Reset();
        m_draws[k] = VegDrawData{};
    }
    m_gpuReady = false;
}

}  // namespace si
