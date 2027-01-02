#include "scene/Terrain.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#include "core/DescriptorHeap.h"
#include "core/Log.h"
#include "core/Uploader.h"

using namespace DirectX;

namespace si {
namespace {

constexpr float kIslandRadius = 172.0f;  // 陆地半径（米），配合掩码形成海岸线
constexpr float kHalf = Terrain::kWorldSize * 0.5f;
constexpr float kHeightCell = Terrain::kWorldSize / static_cast<float>(Terrain::kHeightRes - 1);

inline uint32_t Hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

inline float HashToUnit(uint32_t h) {
    return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);  // [0,1)
}

// 平滑值噪声
float ValueNoise(float x, float y, uint32_t seed) {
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
    return (a00 + (a10 - a00) * ux) + ((a01 + (a11 - a01) * ux) - (a00 + (a10 - a00) * ux)) * uy;
}

float Fbm(float x, float y, int octaves, uint32_t seed) {
    float sum = 0.0f;
    float amp = 0.5f;
    float norm = 0.0f;
    float fx = x;
    float fy = y;
    for (int i = 0; i < octaves; ++i) {
        sum += ValueNoise(fx, fy, seed + static_cast<uint32_t>(i) * 97u) * amp;
        norm += amp;
        fx = fx * 2.03f + 17.3f;
        fy = fy * 2.03f + 9.7f;
        amp *= 0.5f;
    }
    return sum / std::max(norm, 1e-5f);
}

float Saturate(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

// 0..1 平滑过渡
float Smooth01(float t) {
    t = Saturate(t);
    return t * t * (3.0f - 2.0f * t);
}

float SmoothStep(float a, float b, float x) {
    if (b <= a) return x >= b ? 1.0f : 0.0f;
    return Smooth01((x - a) / (b - a));
}

}  // namespace

// ─────────────────────────────────────────────────────────────
// CPU 生成入口
// ─────────────────────────────────────────────────────────────
void Terrain::Generate(uint32_t seed, const std::vector<XMFLOAT2>& trail,
                       const std::vector<XMFLOAT2>& keepNarrow,
                       const std::vector<std::vector<XMFLOAT2>>& sideTrails,
                       const std::vector<Gully>& gullies,
                       const std::vector<PavilionPad>& pads) {
    const auto begin = std::chrono::high_resolution_clock::now();

    GenerateHeightfield(seed);
    ApplyErosion();
    // 批次7：主线 + 奖励支线统一雕刻（同口径台地/土路）；之后在主线断桥处下挖断崖地裂
    std::vector<std::vector<XMFLOAT2>> trails;
    trails.push_back(trail);
    for (const auto& side : sideTrails) trails.push_back(side);
    ApplyTrailShaping(trails, keepNarrow, seed);
    ApplyGullyCarving(gullies);
    ApplyPavilionPads(pads);
    BakeSplat(seed);
    BuildMesh();

    const auto end = std::chrono::high_resolution_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(end - begin).count();

    LogInfo("地形生成完成: 高度场 %ux%u, splat %ux%u, 顶点 %u, 三角 %u, 耗时 %.0f ms", kHeightRes, kHeightRes,
            kSplatRes, kSplatRes, m_vertexCount, m_indexCount / 3, ms);
}

void Terrain::GenerateHeightfield(uint32_t seed) {
    m_heights.assign(static_cast<size_t>(kHeightRes) * kHeightRes, 0.0f);

    for (uint32_t j = 0; j < kHeightRes; ++j) {
        const float z = -kHalf + static_cast<float>(j) * kHeightCell;
        for (uint32_t i = 0; i < kHeightRes; ++i) {
            const float x = -kHalf + static_cast<float>(i) * kHeightCell;

            // 域扭曲：让海岸线和山脊都变得不规则
            const float wx = Fbm(x * 0.0062f + 11.3f, z * 0.0062f - 4.7f, 3, seed + 1u) - 0.5f;
            const float wz = Fbm(x * 0.0062f - 7.9f, z * 0.0062f + 21.5f, 3, seed + 2u) - 0.5f;
            const float dx = x + wx * 95.0f;
            const float dz = z + wz * 95.0f;

            // 径向衰减掩码（0 = 海，1 = 陆地中心）
            const float d = std::sqrt(dx * dx + dz * dz) / kIslandRadius;
            float mask = 1.0f - SmoothStep(0.50f, 1.02f, d);
            const float coast = Fbm(x * 0.014f, z * 0.014f, 4, seed + 7u);
            mask = Saturate(mask + (coast - 0.5f) * 0.30f);

            // 大形：中心高、靠海平缓（pow 让海岸带变宽，沙滩才有存在感）
            const float base = std::pow(mask, 1.55f) * 25.0f;

            // 中频起伏 + 脊状山体
            const float fn = Fbm(dx * 0.0105f, dz * 0.0105f, 5, seed + 3u);
            const float ridge = 1.0f - std::fabs(Fbm(dx * 0.0155f, dz * 0.0155f, 3, seed + 9u) * 2.0f - 1.0f);
            const float detail = (fn - 0.5f) * 19.0f + (ridge - 0.5f) * 12.0f;

            // 中央山峰（顶部平台感）+ 流水刻沟
            const float peak = std::exp(-(dx * dx + dz * dz) / (2.0f * 42.0f * 42.0f)) * 20.0f * mask;
            const float channel = 1.0f - std::fabs(Fbm(x * 0.020f, z * 0.020f, 4, seed + 13u) * 2.0f - 1.0f);
            const float carve = std::pow(channel, 3.0f) * 3.2f * mask;

            const float land = base + detail * (0.26f + 0.74f * mask) + peak - carve;

            // 海床：固定高度，与远处的海洋平台无缝衔接
            const float seaFloor = -15.0f;
            const float shore = Smooth01(mask / 0.30f);
            const float h = seaFloor + (land - seaFloor) * shore;

            m_heights[static_cast<size_t>(j) * kHeightRes + i] = h;
        }
    }
}

void Terrain::ApplyErosion() {
    const int N = static_cast<int>(kHeightRes);
    std::vector<float> tmp(static_cast<size_t>(N) * N);

    // 1) 坡度加权扩散：高处物质往低处搬，山谷被填平一部分，山脊变柔（简化水力侵蚀）
    for (int it = 0; it < 3; ++it) {
        tmp = m_heights;
        for (int j = 1; j < N - 1; ++j) {
            for (int i = 1; i < N - 1; ++i) {
                const size_t idx = static_cast<size_t>(j) * N + i;
                const float h = m_heights[idx];
                const float hl = m_heights[idx - 1];
                const float hr = m_heights[idx + 1];
                const float hu = m_heights[idx - N];
                const float hd = m_heights[idx + N];
                const float avg = (hl + hr + hu + hd) * 0.25f;
                const float diff = h - avg;
                if (diff <= 0.0f) continue;
                const float k = 0.20f;  // 每轮搬运比例
                tmp[idx] = h - diff * k;
                tmp[idx - 1] += diff * k * 0.25f;
                tmp[idx + 1] += diff * k * 0.25f;
                tmp[idx - N] += diff * k * 0.25f;
                tmp[idx + N] += diff * k * 0.25f;
            }
        }
        m_heights.swap(tmp);
    }

    // 2) 热侵蚀（talus）：超过休止角的坡面被削平，形成干净利落的岩坡
    const float maxDrop = kHeightCell * 1.15f;  // 约 49°
    for (int it = 0; it < 2; ++it) {
        tmp = m_heights;
        for (int j = 1; j < N - 1; ++j) {
            for (int i = 1; i < N - 1; ++i) {
                const size_t idx = static_cast<size_t>(j) * N + i;
                const float h = m_heights[idx];
                float excess = 0.0f;
                float diffs[4];
                const int offs[4] = {-1, 1, -N, N};
                for (int k = 0; k < 4; ++k) {
                    diffs[k] = std::max(0.0f, h - m_heights[idx + offs[k]] - maxDrop);
                    excess += diffs[k];
                }
                if (excess <= 0.0f) continue;
                const float move = excess * 0.5f;
                tmp[idx] = h - move;
                for (int k = 0; k < 4; ++k) {
                    if (diffs[k] > 0.0f) tmp[idx + offs[k]] += move * (diffs[k] / excess);
                }
            }
        }
        m_heights.swap(tmp);
    }
}

// ─────────────────────────────────────────────────────────────
// 关卡地形雕刻：沿 guide 主线压出一条自然山腰台地走廊 + 踩实土路
//   · 横坡被压平 → 上坡侧削成土坎、下坡侧垫出缓肩，远看就是一条「路」，不靠铺灯也能读出路向
//   · 中心线高程沿弧长平滑（窗口 ±7 m，两遍三角核）→ 凸包被削、凹坑填平，走起来像踏出来的山道
//   · 宽度/边界带低频噪声，避免尺子画的直线；近水 / 桥段不雕刻（断桥与浅滩保原样）
//   · keepNarrow（岩石门等）：3 m 内不雕刻，保留天然窄口供「击碎岩石」堵路
// ─────────────────────────────────────────────────────────────
void Terrain::ApplyTrailShaping(const std::vector<std::vector<XMFLOAT2>>& trails,
                                const std::vector<XMFLOAT2>& keepNarrow, uint32_t seed) {
    m_trailMask.clear();
    bool any = false;
    for (const auto& t : trails) {
        if (t.size() >= 2) {
            any = true;
            break;
        }
    }
    if (!any) return;
    m_trailMask.assign(static_cast<size_t>(kHeightRes) * kHeightRes, 0.0f);
    for (size_t ti = 0; ti < trails.size(); ++ti) {
        ApplyOneTrail(trails[ti], keepNarrow, seed, ti == 0);
    }
}

void Terrain::ApplyOneTrail(const std::vector<XMFLOAT2>& trail, const std::vector<XMFLOAT2>& keepNarrow,
                            uint32_t seed, bool logSummary) {
    if (trail.size() < 2) return;

    // 1) 按 ~1 m 弧长重采样折线，记录原始中心线高度与弧长
    struct Node {
        float x, z;
        float h;
    };
    std::vector<Node> nodes;
    for (size_t i = 0; i + 1 < trail.size(); ++i) {
        const float ax = trail[i].x, az = trail[i].y;
        const float bx = trail[i + 1].x, bz = trail[i + 1].y;
        const float dx = bx - ax, dz = bz - az;
        const float len = std::sqrt(dx * dx + dz * dz);
        if (len < 1e-3f) continue;
        const int steps = std::max(1, static_cast<int>(std::ceil(len)));
        for (int k = 0; k < steps; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(steps);
            const float x = ax + dx * t, z = az + dz * t;
            nodes.push_back({x, z, HeightAt(x, z)});
        }
    }
    nodes.push_back({trail.back().x, trail.back().y, HeightAt(trail.back().x, trail.back().y)});
    if (nodes.size() < 2) return;
    const int nodeCount = static_cast<int>(nodes.size());

    // 2) 沿程高度平滑：窗口 ±7 个采样（≈ ±7 m），两遍滑动平均（三角核）
    std::vector<float> smooth(static_cast<size_t>(nodeCount));
    for (int i = 0; i < nodeCount; ++i) smooth[static_cast<size_t>(i)] = nodes[static_cast<size_t>(i)].h;
    constexpr int kWindow = 7;
    std::vector<float> tmpS(static_cast<size_t>(nodeCount));
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < nodeCount; ++i) {
            const int lo = std::max(0, i - kWindow);
            const int hi = std::min(nodeCount - 1, i + kWindow);
            float sum = 0.0f;
            for (int k = lo; k <= hi; ++k) sum += smooth[static_cast<size_t>(k)];
            tmpS[static_cast<size_t>(i)] = sum / static_cast<float>(hi - lo + 1);
        }
        smooth.swap(tmpS);
    }

    // 3) 空间索引：4 m 粗格，每格存「可能影响本格」的折线节点（距节点 ≤ reach + 1 格）
    //   批次6 根治「路肩卡脚」：上坡侧不再是「1.9 m 台面 + 2.8 m 陡削壁」（切出的土坎 45~55°，
    //   比 38° 可走坡度陡，玩家踩到路面外缘就被隐形墙挡住）。改为「坡率封顶削坡」：
    //     从踏面边缘起，把高于 target + kBankSlope·(d-halfW) 的山体削掉——
    //     高于此斜面的山体被削成 kBankSlope（23.7°）的缓坡土坎（与沿线爬坡合成约 ≤35° 仍可走），
    //     低于此斜面的自然缓坡原样保留。影响半径 kCutR1（10 m）处平滑收回。
    //   下坡侧仍只垫 kFill 比例（矮肩），绝不抬高海岸 / 压陡下坡。
    constexpr float kHalfW = 1.9f;       // 踏面半宽（被噪声 ±0.35 m 调制）
    constexpr float kBankSlope = 0.44f;  // 上坡削坡封顶坡率 tan(23.7°)；与沿线爬坡（≤~27°）合成仍 ≤35° 可走
    constexpr float kCutR0 = 7.0f;       // 削坡全量保持到 7.0 m
    constexpr float kCutR1 = 10.0f;      // 10.0 m 平滑收回原地形
    constexpr float kHalfWDown = 1.2f;   // 下坡侧垫肩半宽
    constexpr float kBlendDown = 2.6f;   // 下坡侧过渡带
    constexpr float kFill = 0.30f;       // 下坡侧抬升比例（只垫一点路肩）
    constexpr float kHalfWNotch = 1.05f; // 岩石隘口「窄槽」雕刻半宽（近隘口 3 m 内改用窄槽：只沿中心线压平，
    constexpr float kBlendNotch = 1.25f; //   两侧仍留天然陡壁 → 走廊仍 ≤2.6 m 岩石照旧堵死，但上坡打石头的路不卡脚）
    constexpr float kReach = std::max(kCutR1, kHalfWDown + 0.2f + kBlendDown) + 0.4f;
    constexpr float kCell = 4.0f;
    const int gridDim = static_cast<int>(std::ceil(kWorldSize / kCell));
    std::vector<std::vector<int>> buckets(static_cast<size_t>(gridDim) * gridDim);
    const float stamp = kReach + kCell;
    for (int ni = 0; ni < nodeCount; ++ni) {
        const Node& n = nodes[static_cast<size_t>(ni)];
        const int x0 = std::clamp(static_cast<int>(std::floor((n.x - stamp + kHalf) / kCell)), 0, gridDim - 1);
        const int x1 = std::clamp(static_cast<int>(std::floor((n.x + stamp + kHalf) / kCell)), 0, gridDim - 1);
        const int z0 = std::clamp(static_cast<int>(std::floor((n.z - stamp + kHalf) / kCell)), 0, gridDim - 1);
        const int z1 = std::clamp(static_cast<int>(std::floor((n.z + stamp + kHalf) / kCell)), 0, gridDim - 1);
        for (int cz = z0; cz <= z1; ++cz)
            for (int cx = x0; cx <= x1; ++cx) buckets[static_cast<size_t>(cz) * gridDim + cx].push_back(ni);
    }

    // 4) 对每个受影响的粗格 → 逐高度场采样点求「到折线最近点」并雕刻
    const int N = static_cast<int>(kHeightRes);
    const float reach2 = kReach * kReach;
    size_t carved = 0;
    for (int cz = 0; cz < gridDim; ++cz) {
        for (int cx = 0; cx < gridDim; ++cx) {
            const std::vector<int>& list = buckets[static_cast<size_t>(cz) * gridDim + cx];
            if (list.empty()) continue;
            const float cellX0 = -kHalf + static_cast<float>(cx) * kCell;
            const float cellZ0 = -kHalf + static_cast<float>(cz) * kCell;
            const int i0 = std::clamp(static_cast<int>(std::floor((cellX0 + kHalf) / kHeightCell)), 0, N - 1);
            const int i1 = std::clamp(static_cast<int>(std::ceil((cellX0 + kCell + kHalf) / kHeightCell)), 0, N - 1);
            const int j0 = std::clamp(static_cast<int>(std::floor((cellZ0 + kHalf) / kHeightCell)), 0, N - 1);
            const int j1 = std::clamp(static_cast<int>(std::ceil((cellZ0 + kCell + kHalf) / kHeightCell)), 0, N - 1);

            for (int j = j0; j <= j1; ++j) {
                const float z = -kHalf + static_cast<float>(j) * kHeightCell;
                for (int i = i0; i <= i1; ++i) {
                    const float x = -kHalf + static_cast<float>(i) * kHeightCell;

                    float bestD2 = 1e18f;
                    int bestSeg = -1;
                    float bestT = 0.0f;
                    for (int k : list) {
                        if (k + 1 >= nodeCount) continue;
                        const Node& a = nodes[static_cast<size_t>(k)];
                        const Node& b = nodes[static_cast<size_t>(k + 1)];
                        const float vx = b.x - a.x, vz = b.z - a.z;
                        const float len2 = vx * vx + vz * vz;
                        float t = 0.0f;
                        if (len2 > 1e-8f) t = ((x - a.x) * vx + (z - a.z) * vz) / len2;
                        t = std::clamp(t, 0.0f, 1.0f);
                        const float dx = x - (a.x + vx * t), dz = z - (a.z + vz * t);
                        const float d2 = dx * dx + dz * dz;
                        if (d2 < bestD2) {
                            bestD2 = d2;
                            bestSeg = k;
                            bestT = t;
                        }
                    }
                    if (bestSeg < 0 || bestD2 > reach2) continue;

                    const size_t idx = static_cast<size_t>(j) * N + i;
                    const float hOrig = m_heights[idx];
                    // 近水 / 桥段不雕刻（原始高度太低 = 水面、浅滩、断桥缺口）
                    const float land = Smooth01((hOrig - 1.1f) / 1.6f);
                    if (land <= 0.0f) continue;

                    const float d = std::sqrt(bestD2);
                    const float wob = Fbm(x * 0.10f, z * 0.10f, 2, seed + 77u) - 0.5f;   // 噪声边界

                    const float target = smooth[static_cast<size_t>(bestSeg)] +
                                         (smooth[static_cast<size_t>(bestSeg + 1)] -
                                          smooth[static_cast<size_t>(bestSeg)]) * bestT;
                    const float halfW = kHalfW + wob * 0.7f;
                    // 上坡封顶斜面：从踏面边缘起按 kBankSlope 抬升，高于此面的山体削掉
                    const float ramp = target + kBankSlope * std::max(d - halfW, 0.0f);

                    if (land <= 0.0f) continue;

                    // 隘口因子：岩石门 3 m 内 = 0（窄槽模式），3→7.5 m 平滑过渡到 1（正常宽台地模式）
                    float protect = 1.0f;
                    for (const XMFLOAT2& c : keepNarrow) {
                        const float ddx = x - c.x, ddz = z - c.y;
                        protect = std::min(protect, Smooth01((std::sqrt(ddx * ddx + ddz * ddz) - 3.0f) / 4.5f));
                    }

                    // A) 宽台地雕刻（离隘口较远）：上坡按封顶斜面削坡，下坡只垫 30% 矮肩
                    float hWide = hOrig;
                    if (hOrig > ramp) {
                        const float w = (1.0f - SmoothStep(kCutR0, kCutR1, d)) * land;
                        if (w > 0.0f) hWide = hOrig - (hOrig - ramp) * w;
                    } else if (hOrig < target) {
                        const float midW = kHalfWDown + wob * 0.4f;
                        const float w = (1.0f - SmoothStep(midW, midW + kBlendDown, d)) * land;
                        if (w > 0.0f) hWide = hOrig + (target - hOrig) * w * kFill;
                    }

                    // B) 隘口窄槽雕刻（岩石门 3 m 内）：只把中心线 ~2 m 宽压成平缓槽底（削到 target），
                    //    两侧 1.25 m 过渡后仍是天然陡壁 → 不卡脚、又不会把隘口拓宽成能绕过岩石
                    float hTight = hOrig;
                    {
                        const float hwT = kHalfWNotch + wob * 0.25f;
                        const float wT = (1.0f - SmoothStep(hwT, hwT + kBlendNotch, d)) * land;
                        if (wT > 0.0f) {
                            if (hOrig > target) {
                                hTight = hOrig - (hOrig - target) * wT;
                            } else {
                                hTight = hOrig + (target - hOrig) * wT * kFill;
                            }
                        }
                    }

                    float newH = hWide;
                    if (protect < 1.0f) newH = hTight + (hWide - hTight) * protect;
                    if (std::fabs(newH - hOrig) < 0.001f) continue;
                    m_heights[idx] = newH;

                    // 踩实土路 splat：正常段宽 ~3.6 m；隘口窄槽收窄 ~2.7 m，仍顺路画到岩石脚下
                    const float edge = 1.8f + wob * 0.4f - (1.0f - protect) * 0.45f;
                    const float tread = (1.0f - SmoothStep(0.8f, edge, d)) * land;
                    if (tread > m_trailMask[idx]) m_trailMask[idx] = tread;
                    if (std::fabs(newH - hOrig) > 0.02f) ++carved;
                }
            }
        }
    }

    float length = 0.0f;
    for (size_t i = 0; i + 1 < trail.size(); ++i) {
        const float dx = trail[i + 1].x - trail[i].x, dz = trail[i + 1].y - trail[i].y;
        length += std::sqrt(dx * dx + dz * dz);
    }
    if (logSummary) {
        LogInfo("关卡地形雕刻：沿主线 %.0f m 压出山腰台地（踏面半宽 %.1f m；上坡封顶坡率 %.2f ≤%.0f° 削至 %.1f m 收回；"
                "隘口 3 m 内窄槽半宽 %.2f m；下坡垫肩 %.0f%%），雕刻 %zu 采样点",
                length, kHalfW, kBankSlope, std::atan(kBankSlope) * 57.2958f, kCutR1, kHalfWNotch,
                kFill * 100.0f, carved);
    } else {
        LogInfo("支线地形雕刻：%.0f m 支线压出台地+土路，雕刻 %zu 采样点", length, carved);
    }
}

// ─────────────────────────────────────────────────────────────
// 批次7：断崖地裂雕刻——沿 a→b 切一条陡壁沟槽（主线断桥的「必过跳跃」地形依托）
//   · 垂直于沟轴：halfWidth 内全深（沟底可站但低于两侧 ≥depth），blend 内收回 → 壁坡 depth/blend（≈82° 不可走）
//   · 沿沟轴向：两端 taper 缓坡收回（坡率 ≈ depth/taper ≈ 25°，可走 = 掉进沟里能沿沟底爬出去，不软锁）
//   · 近水（原高 < 1.1 m）与海底不切，避免在浅滩/海边开出无意义的深坑
// ─────────────────────────────────────────────────────────────
void Terrain::ApplyGullyCarving(const std::vector<Gully>& gullies) {
    if (gullies.empty()) return;
    const int N = static_cast<int>(kHeightRes);
    size_t carved = 0;
    for (const Gully& g : gullies) {
        const float vx = g.b.x - g.a.x, vz = g.b.y - g.a.y;
        const float len2 = vx * vx + vz * vz;
        if (len2 < 1e-4f || g.depth <= 0.0f) continue;
        const float len = std::sqrt(len2);
        const float ux = vx / len, uz = vz / len;
        const float reach = g.halfWidth + g.blend;
        const float minX = std::min(g.a.x, g.b.x) - reach;
        const float maxX = std::max(g.a.x, g.b.x) + reach;
        const float minZ = std::min(g.a.y, g.b.y) - reach;
        const float maxZ = std::max(g.a.y, g.b.y) + reach;
        const int i0 = std::clamp(static_cast<int>(std::floor((minX + kHalf) / kHeightCell)), 0, N - 1);
        const int i1 = std::clamp(static_cast<int>(std::ceil((maxX + kHalf) / kHeightCell)), 0, N - 1);
        const int j0 = std::clamp(static_cast<int>(std::floor((minZ + kHalf) / kHeightCell)), 0, N - 1);
        const int j1 = std::clamp(static_cast<int>(std::ceil((maxZ + kHalf) / kHeightCell)), 0, N - 1);
        for (int j = j0; j <= j1; ++j) {
            const float z = -kHalf + static_cast<float>(j) * kHeightCell;
            for (int i = i0; i <= i1; ++i) {
                const float x = -kHalf + static_cast<float>(i) * kHeightCell;
                const float dx = x - g.a.x, dz = z - g.a.y;
                const float s = dx * ux + dz * uz;
                if (s < 0.0f || s > len) continue;
                const float d = std::fabs(dz * ux - dx * uz);
                if (d >= reach) continue;
                const float p = 1.0f - SmoothStep(g.halfWidth, reach, d);
                if (p <= 0.0f) continue;
                float endFade = 1.0f;
                if (g.taperA > 0.01f) endFade = std::min(endFade, Smooth01(s / g.taperA));
                if (g.taperB > 0.01f) endFade = std::min(endFade, Smooth01((len - s) / g.taperB));
                const float drop = g.depth * p * endFade;
                if (drop <= 1e-4f) continue;
                const size_t idx = static_cast<size_t>(j) * N + i;
                const float h = m_heights[idx];
                if (h < 1.1f) continue;   // 近水不切
                m_heights[idx] = h - drop;
                ++carved;
            }
        }
    }
    LogInfo("断崖地裂雕刻：%zu 条沟槽（陡壁+两端缓坡），下挖 %zu 采样点", gullies.size(), carved);
}

// 批次31：观景凉亭地基压台——把「台基 8×8 + 正面楼梯走廊」整块削/垫到同一水平面（梯底地面高度），
//   外圈 2.6 m 平滑放坡回自然地形；台面/立柱不再被山坡穿模，楼梯也落地不悬空。
void Terrain::ApplyPavilionPads(const std::vector<PavilionPad>& pads) {
    if (pads.empty()) return;
    const int N = static_cast<int>(kHeightRes);
    size_t moved = 0;
    for (const PavilionPad& p : pads) {
        const float c = std::cos(p.yaw), s = std::sin(p.yaw);
        const float fwdX = s, fwdZ = c;
        const float bx = p.center.x + fwdX * (p.halfD + p.stairLen);
        const float bz = p.center.y + fwdZ * (p.halfD + p.stairLen);
        const float level = HeightAt(bx, bz);   // 梯底现有地形高度（整形基准）
        const float zExt = p.halfD + p.stairLen * 0.5f;   // 矩形局部 z 范围 [-halfD, halfD+stairLen] 之半长（中心偏移 +stairLen/2）
        const float zShift = p.stairLen * 0.5f;
        const float reach = 2.6f;
        const float rad = std::sqrt(p.halfW * p.halfW + zExt * zExt) + reach + 1.0f;
        const float ccx = p.center.x + fwdX * zShift, ccz = p.center.y + fwdZ * zShift;
        const int i0 = std::clamp(static_cast<int>(std::floor((ccx - rad + kHalf) / kHeightCell)), 0, N - 1);
        const int i1 = std::clamp(static_cast<int>(std::ceil((ccx + rad + kHalf) / kHeightCell)), 0, N - 1);
        const int j0 = std::clamp(static_cast<int>(std::floor((ccz - rad + kHalf) / kHeightCell)), 0, N - 1);
        const int j1 = std::clamp(static_cast<int>(std::ceil((ccz + rad + kHalf) / kHeightCell)), 0, N - 1);
        for (int j = j0; j <= j1; ++j) {
            const float z = -kHalf + static_cast<float>(j) * kHeightCell;
            for (int i = i0; i <= i1; ++i) {
                const float x = -kHalf + static_cast<float>(i) * kHeightCell;
                const float dx = x - p.center.x, dz = z - p.center.y;
                const float lx = dx * c - dz * s;
                const float lz = dx * s + dz * c - zShift;
                const float ox = std::max(0.0f, std::fabs(lx) - p.halfW);
                const float oz = std::max(0.0f, std::fabs(lz) - zExt);
                const float outD = std::sqrt(ox * ox + oz * oz);
                if (outD >= reach) continue;
                const float w = 1.0f - Smooth01(outD / reach);
                if (w <= 0.001f) continue;
                const size_t idx = static_cast<size_t>(j) * N + i;
                const float h = m_heights[idx];
                if (h < 1.1f) continue;   // 近水不动
                m_heights[idx] = h + (level - h) * w;
                ++moved;
            }
        }
    }
    LogInfo("观景凉亭地基压台：%zu 座凉亭削/垫至梯底水平（外圈 2.6 m 放坡），整形 %zu 采样点", pads.size(), moved);
}

void Terrain::BakeSplat(uint32_t seed) {
    m_splat.assign(static_cast<size_t>(kSplatRes) * kSplatRes * 4, 0);
    const float splatCell = kWorldSize / static_cast<float>(kSplatRes - 1);

    for (uint32_t j = 0; j < kSplatRes; ++j) {
        const float z = -kHalf + static_cast<float>(j) * splatCell;
        for (uint32_t i = 0; i < kSplatRes; ++i) {
            const float x = -kHalf + static_cast<float>(i) * splatCell;
            const float h = HeightAt(x, z);
            const XMFLOAT3 n = SampleNormal(x, z, kHeightCell * 2.0f);
            const float slope = 1.0f - Saturate(n.y);

            // 噪声扰动阈值，避免出现规则的等高线圈
            const float nv = Fbm(x * 0.055f, z * 0.055f, 3, seed + 31u) - 0.5f;

            const float slopeRock = Smooth01((slope - 0.60f + nv * 0.10f) / 0.28f);
            const float highRock = Smooth01((h - 38.0f + nv * 3.0f) / 8.0f);
            float rockW = std::max(slopeRock, highRock);
            if (h < -1.0f) rockW *= Smooth01((slope - 0.55f) / 0.25f);  // 水下基本不露岩

            const float grassBand = Smooth01((h - (2.2f + nv * 1.6f)) / 3.2f);
            const float seaW = Saturate(-h / 2.2f);

            const float land = 1.0f - seaW;
            const float wRockBase = rockW * land;
            const float rest = land - wRockBase;
            const float wGrassBase = grassBand * (1.0f - rockW) * land;
            const float wSandBase = std::max(rest - wGrassBase, 0.0f);

            // 关卡地形雕刻：踩实土路（草全让位、岩面压掉 65%，差额补给土色 → 远看一条浅色路带）
            float wRock = wRockBase;
            float wGrass = wGrassBase;
            float wSand = wSandBase;
            if (!m_trailMask.empty()) {
                const float tm = m_trailMask[static_cast<size_t>(j) * kSplatRes + i];
                if (tm > 0.0f) {
                    wRock = wRockBase * (1.0f - 0.65f * tm);
                    wGrass = wGrassBase * (1.0f - tm);
                    wSand = wSandBase + (wRockBase - wRock) + (wGrassBase - wGrass);
                }
            }

            float sum = wRock + wSand + wGrass + seaW;
            sum = std::max(sum, 1e-4f);

            uint8_t* p = m_splat.data() + (static_cast<size_t>(j) * kSplatRes + i) * 4;
            p[0] = static_cast<uint8_t>(Saturate(wRock / sum) * 255.0f + 0.5f);
            p[1] = static_cast<uint8_t>(Saturate(wSand / sum) * 255.0f + 0.5f);
            p[2] = static_cast<uint8_t>(Saturate(wGrass / sum) * 255.0f + 0.5f);
            p[3] = static_cast<uint8_t>(Saturate(seaW / sum) * 255.0f + 0.5f);
        }
    }
}

XMFLOAT3 Terrain::SampleNormal(float x, float z, float spacing) const {
    const float hl = HeightAt(x - spacing, z);
    const float hr = HeightAt(x + spacing, z);
    const float hb = HeightAt(x, z - spacing);
    const float hf = HeightAt(x, z + spacing);
    XMFLOAT3 n{hl - hr, 2.0f * spacing, hb - hf};
    const float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    if (len < 1e-6f) return XMFLOAT3(0.0f, 1.0f, 0.0f);
    return XMFLOAT3(n.x / len, n.y / len, n.z / len);
}

XMFLOAT4 Terrain::VertexColorAt(float x, float z, float height) const {
    const float avg = 0.25f * (HeightAt(x - 1.3f, z) + HeightAt(x + 1.3f, z) + HeightAt(x, z - 1.3f) +
                               HeightAt(x, z + 1.3f));
    const float cavity = avg - height;  // >0 位于凹处 → 更暗
    const float ao = std::clamp(0.88f + cavity * 0.35f, 0.58f, 1.0f);

    // 低频色相抖动：暖处偏黄、冷处偏青，打破平涂
    const float t = Fbm(x * 0.075f, z * 0.075f, 3, 91u);
    return XMFLOAT4(1.0f - 0.05f * t, 1.0f - 0.015f * t, 1.0f - 0.09f * t, ao);
}

void Terrain::BuildMesh() {
    // M1 用统一密度网格（2m 一格）：相邻块共享完全一致的顶点坐标与法线，
    // 不会出现 LOD 接缝；分块只是为了将来做视锥剔除/动态 LOD。
    constexpr int kChunkGrid = 8;
    constexpr int kCellsPerChunk = 24;  // 48m / 24 = 2.0m
    const float chunkSize = kWorldSize / static_cast<float>(kChunkGrid);

    m_vertices.clear();
    m_indices.clear();
    m_vertices.reserve(64000);
    m_indices.reserve(240000);

    for (int cz = 0; cz < kChunkGrid; ++cz) {
        for (int cx = 0; cx < kChunkGrid; ++cx) {
            const int cells = kCellsPerChunk;
            const float cell = chunkSize / static_cast<float>(cells);
            const float originX = -kHalf + static_cast<float>(cx) * chunkSize;
            const float originZ = -kHalf + static_cast<float>(cz) * chunkSize;
            const uint32_t base = static_cast<uint32_t>(m_vertices.size());
            const int stride = cells + 1;

            for (int j = 0; j <= cells; ++j) {
                const float wz = originZ + static_cast<float>(j) * cell;
                for (int i = 0; i <= cells; ++i) {
                    const float wx = originX + static_cast<float>(i) * cell;
                    TerrainVertex v;
                    v.position = XMFLOAT3(wx, HeightAt(wx, wz), wz);
                    v.normal = SampleNormal(wx, wz, 1.6f);
                    v.uv = XMFLOAT2((wx + kHalf) / kWorldSize, (wz + kHalf) / kWorldSize);
                    v.color = VertexColorAt(wx, wz, v.position.y);
                    m_vertices.push_back(v);
                }
            }

            for (int j = 0; j < cells; ++j) {
                for (int i = 0; i < cells; ++i) {
                    const uint32_t v0 = base + static_cast<uint32_t>(j * stride + i);
                    const uint32_t v1 = v0 + 1;
                    const uint32_t v2 = v0 + static_cast<uint32_t>(stride);
                    const uint32_t v3 = v2 + 1;
                    m_indices.push_back(v0);
                    m_indices.push_back(v1);
                    m_indices.push_back(v3);
                    m_indices.push_back(v0);
                    m_indices.push_back(v3);
                    m_indices.push_back(v2);
                }
            }
        }
    }

    // 海洋平台：2 个三角形铺到 ±3km，UV 固定指向 splat 的深海像素，
    // 让地形边界消失在远处雾里（M3 的真实海水 Pass 会覆盖这一层）。
    {
        constexpr float kSeaY = -15.2f;  // 略低于海床，接缝被雾吞掉
        constexpr float kSeaExtent = 3000.0f;
        const uint32_t seaBase = static_cast<uint32_t>(m_vertices.size());
        TerrainVertex sv{};
        sv.normal = XMFLOAT3(0.0f, 1.0f, 0.0f);
        sv.uv = XMFLOAT2(0.02f, 0.02f);
        // 与海床的顶点色保持一致，否则远处会出现一块可见的方形边界
        sv.color = XMFLOAT4(0.975f, 0.990f, 0.955f, 0.88f);

        sv.position = XMFLOAT3(-kSeaExtent, kSeaY, -kSeaExtent);
        m_vertices.push_back(sv);
        sv.position = XMFLOAT3(kSeaExtent, kSeaY, -kSeaExtent);
        m_vertices.push_back(sv);
        sv.position = XMFLOAT3(kSeaExtent, kSeaY, kSeaExtent);
        m_vertices.push_back(sv);
        sv.position = XMFLOAT3(-kSeaExtent, kSeaY, kSeaExtent);
        m_vertices.push_back(sv);

        m_indices.push_back(seaBase + 0);
        m_indices.push_back(seaBase + 1);
        m_indices.push_back(seaBase + 2);
        m_indices.push_back(seaBase + 0);
        m_indices.push_back(seaBase + 2);
        m_indices.push_back(seaBase + 3);
    }

    m_vertexCount = static_cast<uint32_t>(m_vertices.size());
    m_indexCount = static_cast<uint32_t>(m_indices.size());
    LogInfo("地形网格: %d×%d 块 × %d 格(2m)，含 3km 海洋平台", kChunkGrid, kChunkGrid, kCellsPerChunk);
}

// ─────────────────────────────────────────────────────────────
// GPU 资源（设备丢失后可单独重建）
// ─────────────────────────────────────────────────────────────
void Terrain::CreateGpu(ID3D12Device* device, DescriptorHeap& srvHeap, Uploader& uploader, uint32_t splatSrvIndex) {
    const uint64_t vbBytes = static_cast<uint64_t>(m_vertices.size()) * sizeof(TerrainVertex);
    const uint64_t ibBytes = static_cast<uint64_t>(m_indices.size()) * sizeof(uint32_t);

    {
        const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
        const D3D12_RESOURCE_DESC desc = BufferDesc(vbBytes);
        SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                 D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_vb)),
                 "CreateCommittedResource(TerrainVB)");
        m_vb->SetName(L"TerrainVertexBuffer");
        uploader.UploadBuffer(m_vb.Get(), m_vertices.data(), vbBytes, 0,
                              D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    }
    {
        const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
        const D3D12_RESOURCE_DESC desc = BufferDesc(ibBytes);
        SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                 D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_ib)),
                 "CreateCommittedResource(TerrainIB)");
        m_ib->SetName(L"TerrainIndexBuffer");
        uploader.UploadBuffer(m_ib.Get(), m_indices.data(), ibBytes, 0, D3D12_RESOURCE_STATE_INDEX_BUFFER);
    }
    {
        const D3D12_HEAP_PROPERTIES heap = HeapProps(D3D12_HEAP_TYPE_DEFAULT);
        const D3D12_RESOURCE_DESC desc = Texture2DDesc(kSplatRes, kSplatRes, DXGI_FORMAT_R8G8B8A8_UNORM, 1);
        SI_CHECK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                 D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                 IID_PPV_ARGS(&m_splatTex)),
                 "CreateCommittedResource(TerrainSplat)");
        m_splatTex->SetName(L"TerrainSplat");
        uploader.UploadTexture2D(m_splatTex.Get(), m_splat.data(), kSplatRes, kSplatRes, DXGI_FORMAT_R8G8B8A8_UNORM);

        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MostDetailedMip = 0;
        srv.Texture2D.MipLevels = 1;
        srv.Texture2D.ResourceMinLODClamp = 0.0f;
        device->CreateShaderResourceView(m_splatTex.Get(), &srv, srvHeap.Cpu(splatSrvIndex));
        m_splatSrvIndex = splatSrvIndex;
    }

    LogInfo("地形 GPU 资源就绪: VB %.2f MB, IB %.2f MB, splat %upx", static_cast<double>(vbBytes) / (1024.0 * 1024.0),
            static_cast<double>(ibBytes) / (1024.0 * 1024.0), kSplatRes);
}

void Terrain::DestroyGpu() {
    m_vb.Reset();
    m_ib.Reset();
    m_splatTex.Reset();
}

D3D12_VERTEX_BUFFER_VIEW Terrain::VertexView() const {
    D3D12_VERTEX_BUFFER_VIEW view{};
    view.BufferLocation = m_vb->GetGPUVirtualAddress();
    view.SizeInBytes = static_cast<UINT>(m_vertices.size() * sizeof(TerrainVertex));
    view.StrideInBytes = sizeof(TerrainVertex);
    return view;
}

D3D12_INDEX_BUFFER_VIEW Terrain::IndexView() const {
    D3D12_INDEX_BUFFER_VIEW view{};
    view.BufferLocation = m_ib->GetGPUVirtualAddress();
    view.SizeInBytes = static_cast<UINT>(m_indices.size() * sizeof(uint32_t));
    view.Format = DXGI_FORMAT_R32_UINT;
    return view;
}

XMFLOAT3 Terrain::NormalAt(float x, float z) const { return SampleNormal(x, z, 1.6f); }

XMFLOAT4 Terrain::SplatAt(float x, float z) const {
    if (m_splat.empty()) return XMFLOAT4(0.0f, 0.0f, 1.0f, 0.0f);

    // 与高度场同一套世界坐标映射：像素中心对齐（i + 0.5 对应格子中心）
    const float cell = kWorldSize / static_cast<float>(kSplatRes - 1);
    const float u = std::clamp((x + kHalf) / cell, 0.0f, static_cast<float>(kSplatRes - 1));
    const float v = std::clamp((z + kHalf) / cell, 0.0f, static_cast<float>(kSplatRes - 1));
    const int x0 = static_cast<int>(u);
    const int z0 = static_cast<int>(v);
    const int x1 = std::min(x0 + 1, static_cast<int>(kSplatRes - 1));
    const int z1 = std::min(z0 + 1, static_cast<int>(kSplatRes - 1));
    const float fx = u - static_cast<float>(x0);
    const float fz = v - static_cast<float>(z0);
    const int N = static_cast<int>(kSplatRes);

    auto texel = [&](int ix, int iz) {
        const uint8_t* p = m_splat.data() + (static_cast<size_t>(iz) * N + ix) * 4;
        return XMFLOAT4(p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, p[3] / 255.0f);
    };
    const XMFLOAT4 c00 = texel(x0, z0);
    const XMFLOAT4 c10 = texel(x1, z0);
    const XMFLOAT4 c01 = texel(x0, z1);
    const XMFLOAT4 c11 = texel(x1, z1);
    auto lerp4 = [&](const XMFLOAT4& a, const XMFLOAT4& b, float t) {
        return XMFLOAT4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t,
                        a.w + (b.w - a.w) * t);
    };
    const XMFLOAT4 top = lerp4(c00, c10, fx);
    const XMFLOAT4 bottom = lerp4(c01, c11, fx);
    const XMFLOAT4 r = lerp4(top, bottom, fz);
    const float sum = std::max(r.x + r.y + r.z + r.w, 1e-4f);
    return XMFLOAT4(r.x / sum, r.y / sum, r.z / sum, r.w / sum);
}

float Terrain::HeightAt(float x, float z) const {
    if (m_heights.empty()) return 0.0f;

    const float u = (x + kHalf) / kHeightCell;
    const float v = (z + kHalf) / kHeightCell;
    const float maxIndex = static_cast<float>(kHeightRes - 1);
    const float cu = std::clamp(u, 0.0f, maxIndex);
    const float cv = std::clamp(v, 0.0f, maxIndex);

    const int x0 = static_cast<int>(cu);
    const int z0 = static_cast<int>(cv);
    const int x1 = std::min(x0 + 1, static_cast<int>(kHeightRes - 1));
    const int z1 = std::min(z0 + 1, static_cast<int>(kHeightRes - 1));
    const float fx = cu - static_cast<float>(x0);
    const float fz = cv - static_cast<float>(z0);

    const int N = static_cast<int>(kHeightRes);
    const float h00 = m_heights[static_cast<size_t>(z0) * N + x0];
    const float h10 = m_heights[static_cast<size_t>(z0) * N + x1];
    const float h01 = m_heights[static_cast<size_t>(z1) * N + x0];
    const float h11 = m_heights[static_cast<size_t>(z1) * N + x1];

    const float top = h00 + (h10 - h00) * fx;
    const float bottom = h01 + (h11 - h01) * fx;
    return top + (bottom - top) * fz;
}

float Terrain::TrailWeightAt(float x, float z) const {
    if (m_trailMask.empty()) return 0.0f;

    const float u = (x + kHalf) / kHeightCell;
    const float v = (z + kHalf) / kHeightCell;
    const float maxIndex = static_cast<float>(kHeightRes - 1);
    const float cu = std::clamp(u, 0.0f, maxIndex);
    const float cv = std::clamp(v, 0.0f, maxIndex);

    const int x0 = static_cast<int>(cu);
    const int z0 = static_cast<int>(cv);
    const int x1 = std::min(x0 + 1, static_cast<int>(kHeightRes - 1));
    const int z1 = std::min(z0 + 1, static_cast<int>(kHeightRes - 1));
    const float fx = cu - static_cast<float>(x0);
    const float fz = cv - static_cast<float>(z0);

    const int N = static_cast<int>(kHeightRes);
    const float w00 = m_trailMask[static_cast<size_t>(z0) * N + x0];
    const float w10 = m_trailMask[static_cast<size_t>(z0) * N + x1];
    const float w01 = m_trailMask[static_cast<size_t>(z1) * N + x0];
    const float w11 = m_trailMask[static_cast<size_t>(z1) * N + x1];
    const float top = w00 + (w10 - w00) * fx;
    const float bottom = w01 + (w11 - w01) * fx;
    return top + (bottom - top) * fz;
}

}  // namespace si
