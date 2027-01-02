#include "world/WorldRuntime.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "core/Log.h"
#include "gameplay/FallRespawn.h"   // P2 V-18：上船点水深阈值与 FallGuard 同源（kFallDepthIn）
#include "scene/Terrain.h"
#include "world/IniDoc.h"

namespace si {
namespace {

std::wstring NarrowToWide(const std::string& text) {
    // ini 路径里只会有 ASCII（assets/islands/island_XX.ini），逐字符扩展即可
    return std::wstring(text.begin(), text.end());
}

float Dist2D(float ax, float az, float bx, float bz) {
    const float dx = ax - bx;
    const float dz = az - bz;
    return std::sqrt(dx * dx + dz * dz);
}

// P1 V-11：按一次 E 石块推进一档的距离（米）；方向 = 沿岛心方向（单向单档简化）
constexpr float kBlockPushDist = 1.6f;

// P2 V-19 取景修复：小船烘焙包围盒（tools/bake_props.py build_boat：局部 X -2.74..2.62 / Z -1.12..1.12），
//   Props::Place 统一按 scale 1.55 摆放；船固定在 [route] dock 处。
//   水平包围盒外接圆半径 = hypot(半长, 半宽)，与船朝向无关，用于「出生点不得落在船体包围盒内」的离线断言。
constexpr float kBoatPlaceScale = 1.55f;
constexpr float kBoatHalfLen = 2.68f * kBoatPlaceScale;   // ≈4.15 m
constexpr float kBoatHalfWid = 1.12f * kBoatPlaceScale;   // ≈1.74 m
constexpr float kBoatFootprintRadius = 4.50f;             // hypot(4.15, 1.74) ≈ 4.50 m

// 仅用于日志输出：非 ASCII 字符按 '?' 显示（不影响实际文件读写）
std::string NarrowForLog(const std::wstring& w) {
    std::string out;
    out.reserve(w.size());
    for (wchar_t c : w) out.push_back((c > 0 && c < 128) ? static_cast<char>(c) : '?');
    return out;
}

// P1 V-08 / P2 V-18：交互物 XZ 碰撞半径（米）——物理阻挡用，和 ini 的可交互半径 radius 是两件事。
//   CollidesInteractable（玩家走路）与 --verify-route 的「岩石挡不挡路 / 上船点」共用这一份，避免各写一套魔数。
constexpr float kLanternBlockRadius = 0.55f;
constexpr float kRockBlockRadius = 0.95f;
// 批次7：推块碰撞半径 0.70→0.92——与石板网格对角半宽（1.25 缩放 ≈0.9 m）一致；
//   窄槽走廊 2.5 m ≤ 2×(0.92+0.35)=2.54 m → 推块真的堵死参道（推离后才让出通道）
constexpr float kBlockBlockRadius = 0.92f;
// P2 V-18：岩石的「必须路过」判定上限——主路径（BFS 最短路）距岩石中心超过这个距离，
//   说明玩家可以完全不碰它走到山顶，岩石就没有起到「堵路」作用（数据需把它挪到路中）。
constexpr float kRockOnPathDist = 3.0f;

}  // namespace

std::wstring WorldRuntime::IslandPath(uint32_t islandId) {
    char name[64] = {};
    std::snprintf(name, sizeof(name), "islands/island_%02u.ini", islandId);

    wchar_t exePath[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (len > 0) {
        const std::filesystem::path candidate =
            std::filesystem::path(exePath).parent_path() / L"assets" / NarrowToWide(name);
        if (std::filesystem::exists(candidate)) return candidate.wstring();
    }
    return (std::filesystem::path(L"assets") / NarrowToWide(name)).wstring();
}

bool WorldRuntime::LoadIsland(uint32_t islandId) {
    m_loaded = false;

    const std::wstring path = IslandPath(islandId);
    IniDoc ini;
    if (!ini.Load(path)) return false;

    IslandDesc desc;
    if (!desc.LoadFromIni(ini)) {
        LogError("岛 %u 数据不完整，加载失败: island_%02u.ini", islandId, islandId);
        return false;
    }
    if (desc.id != islandId) {
        LogWarn("island_%02u.ini 里的 id=%u 与文件名不一致（以文件内容为准）", islandId, desc.id);
    }

    m_desc = desc;
    m_loaded = true;
    return true;
}

bool WorldRuntime::BuildIslandCpu(Terrain* terrain) {
    if (!m_loaded) {
        LogError("BuildIslandCpu：尚未加载任何岛");
        return false;
    }
    m_terrain = terrain;   // B-05：保存弱引用供 QuerySurface 使用（不拥有）
    // CP0：首岛沿用 Renderer 的现有生成路径（Terrain/Vegetation/Props 由 Renderer::Init 生成），
    // 这里只校验 desc 与现行硬编码一致，保证外观与 M7 相同。
    bool ok = true;
    if (std::fabs(m_desc.worldSize - Terrain::kWorldSize) > 0.5f) {
        LogError("岛域边长 %.1f 与 Terrain::kWorldSize（%.1f）不一致：B-07 真多岛生成前必须对齐",
                 m_desc.worldSize, Terrain::kWorldSize);
        ok = false;
    }
    if (m_desc.radius > m_desc.worldSize * 0.5f + 0.5f) {
        LogError("岛半径 %.1f 超过岛域的一半（%.1f）", m_desc.radius, m_desc.worldSize * 0.5f);
        ok = false;
    }

    // B-02：若传入地形（首岛等价），顺便烘焙海图
    m_mapBaked = false;
    if (terrain) {
        m_mapBaked = m_mapBaker.Bake(*terrain, m_desc);
        if (!m_mapBaked) {
            LogError("海图烘焙失败");
            ok = false;
        }
    }

    // B-06：从 desc.interactables 初始化交互系统
    m_interact.Clear();
    m_interact.SetIslandId(m_desc.id);   // B-12：事件归属岛 id 取真实岛 id（不再写死 1）
    for (const InteractableDesc& item : m_desc.interactables) {
        m_interact.Add(item);
    }
    LogInfo("B-06 交互系统已初始化：%zu 个交互物", m_interact.Count());

    // 批次8：机关门解锁绑定（unlock_by → 交互物下标）
    for (BarrierDesc& bd : m_desc.barriers) {
        bd.unlockIdxValid = false;
        for (size_t i = 0; i < m_interact.Count(); ++i) {
            if (m_interact.Desc(static_cast<uint16_t>(i)).id == bd.unlockBy) {
                bd.unlockIdx = static_cast<uint16_t>(i);
                bd.unlockIdxValid = true;
                break;
            }
        }
        if (!bd.unlockIdxValid) {
            LogWarn("机关门 %s 的 unlock_by=%s 找不到对应交互物（门将保持常闭）", bd.id.c_str(),
                    bd.unlockBy.c_str());
        } else {
            LogInfo("机关门 %s：宽 %.1f m / 高 %.1f m，由 %s 入槽解锁", bd.id.c_str(),
                    Dist2D(bd.a.x, bd.a.z, bd.b.x, bd.b.z), bd.height, bd.unlockBy.c_str());
        }
    }

    // B-09：收集物拾取状态归零（重建岛 = 重新收集）
    m_collected.assign(m_desc.collectibles.size(), 0);
    m_collectedCount = 0;
    m_collectEvents.clear();
    LogInfo("B-09 收集物已初始化：%zu 个", m_desc.collectibles.size());

    // 批次2：跳跃平台——预计算顶面世界高度（QuerySurface 覆盖层用），并打印落点信息供摆位核对
    for (JumpPadDesc& pad : m_desc.jumpPads) {
        if (terrain == nullptr) {
            pad.topY = pad.rise;   // 无地形（离线数据自检）：退化为相对高度
            continue;
        }
        pad.topY = terrain->HeightAt(pad.pos.x, pad.pos.z) + pad.rise;
        LogInfo("跳跃平台 %s [%s] @(%.1f, %.1f) 地形 %.2f + 抬升 %.2f = 顶面 %.2f（footprint %.1f×%.1f）",
                pad.id.c_str(), pad.kind.c_str(), pad.pos.x, pad.pos.z,
                pad.topY - pad.rise, pad.rise, pad.topY, pad.halfX * 2.0f, pad.halfZ * 2.0f);
    }
    if (!m_desc.jumpPads.empty()) {
        LogInfo("批次2 跳跃平台：%zu 块（QuerySurface 覆盖层生效）", m_desc.jumpPads.size());
    }
    // 批次30：四岬观景凉亭——以「楼梯底端地面」为网格原点，台面 = 梯底地形 + rise（楼梯自然接路、不悬空）
    for (PavilionDesc& pv : m_desc.pavilions) {
        const float fx = std::sin(pv.yaw), fz = std::cos(pv.yaw);
        const float bx = pv.pos.x + fx * (pv.halfD + pv.stairLen);
        const float bz = pv.pos.z + fz * (pv.halfD + pv.stairLen);
        pv.baseY = terrain ? terrain->HeightAt(bx, bz) : 0.0f;
        pv.floorY = pv.baseY + pv.rise;
        LogInfo("观景凉亭 %s @(%.1f, %.1f) 梯底地面 %.2f + 抬升 %.2f = 台面 %.2f（台面 %.1f×%.1f m，楼梯长 %.1f m yaw %.2f）",
                pv.id.c_str(), pv.pos.x, pv.pos.z, pv.baseY, pv.rise, pv.floorY,
                pv.halfW * 2.0f, pv.halfD * 2.0f, pv.stairLen, pv.yaw);
    }
    if (!m_desc.guide.path.empty()) {
        LogInfo("批次2 参道灯笼线：%zu 顶点 / 常规 %.1f m / 跳跃段 %.1f m", m_desc.guide.path.size(),
                m_desc.guide.spacing, m_desc.guide.jumpSpacing);
    }

    LogInfo("BuildIslandCpu（CP0 首岛等价 no-op）：数据校验 %s%s", ok ? "通过" : "失败",
            terrain ? "；海图已烘焙" : "（未传入地形，跳过海图烘焙）");
    return ok;
}

// ── B-09：收集物拾取 ──
bool WorldRuntime::IsCollected(uint16_t idx) const {
    return idx < m_collected.size() && m_collected[idx] != 0;
}

uint32_t WorldRuntime::TryCollect(float x, float z, float feetY) {
    if (!m_loaded) return 0;
    if (m_collected.size() != m_desc.collectibles.size()) m_collected.assign(m_desc.collectibles.size(), 0);

    const bool checkHeight = feetY < 1e8f;
    uint32_t newly = 0;
    for (size_t i = 0; i < m_desc.collectibles.size(); ++i) {
        if (m_collected[i] != 0) continue;   // 已拾取：不再触发、不重复计数
        const CollectibleDesc& c = m_desc.collectibles[i];
        const float dx = x - c.pos.x;
        const float dz = z - c.pos.z;
        if (dx * dx + dz * dz > c.radius * c.radius) continue;
        if (checkHeight) {
            // 批次7：高度门——必须站在该点支撑面（地形或跳台顶面）上才算拾到
            const SurfaceInfo s = QuerySurface(c.pos.x, c.pos.z);
            if (std::fabs(feetY - s.height) > 0.60f) continue;
        }

        m_collected[i] = 1;
        ++m_collectedCount;
        ++newly;
        const float y = m_terrain ? m_terrain->HeightAt(c.pos.x, c.pos.z) : 0.0f;
        // param = 拾取后的总数（C 的横幅「收集 n / 8」与进度条直接读它，不新增契约字段）
        PushCollectEvent(static_cast<uint16_t>(i), c.pos.x, y, c.pos.z, static_cast<float>(m_collectedCount));
        LogInfo("B-09 收集 %s「%s」@(%.1f, %.1f) 进度 %u / %zu", c.id.c_str(),
                c.name.empty() ? c.id.c_str() : c.name.c_str(), c.pos.x, c.pos.z, m_collectedCount,
                m_desc.collectibles.size());
    }
    return newly;
}

void WorldRuntime::PushCollectEvent(uint16_t id, float x, float y, float z, float param) {
    WorldEvent e{};
    e.type = EventType::Collected;
    e.islandId = m_interact.IslandId();   // B-12：事件归属岛 id（C 按岛清零进度）
    e.id = id;
    e.x = x;
    e.y = y;
    e.z = z;
    e.param = param;
    m_collectEvents.push_back(e);
}

void WorldRuntime::DrainEvents(std::vector<WorldEvent>& out) {
    if (!m_collectEvents.empty()) {
        out.insert(out.end(), m_collectEvents.begin(), m_collectEvents.end());
        m_collectEvents.clear();
    }
    m_interact.DrainEvents(out);
}

// ── P2 V-19：关卡重开（R）──
//   只复位「进度」：交互物状态机 + 推块行程、收集拾取、海图探索/地标发现；
//   地形、植被、道具、海图底图都保持原样（重开不需要重建资产）。
void WorldRuntime::ResetLevel() {
    if (!m_loaded) return;
    m_interact.Reset();
    m_collected.assign(m_desc.collectibles.size(), 0);
    m_collectedCount = 0;
    m_collectEvents.clear();
    if (m_mapBaked) m_mapBaker.ResetExploration();
    LogInfo("[V-19] 世界复位：交互物 %zu 个回初始、收集 0 / %zu、海图迷雾与地标回初始",
            m_interact.Count(), m_desc.collectibles.size());
}

void WorldRuntime::DumpWorld() const {
    if (!m_loaded) {
        LogError("DumpWorld：尚未加载任何岛");
        return;
    }
    const IslandDesc& d = m_desc;
    const std::wstring path = IslandPath(d.id);
    LogInfo("── --dump-world（路线 B / B-01）──");
    LogInfo("数据文件: %s", NarrowForLog(path).c_str());
    d.LogSummary();

    bool pass = true;
    auto check = [&](bool cond, const char* what) {
        if (!cond) {
            LogError("  自检失败: %s", what);
            pass = false;
        }
    };

    check(d.id != 0, "id 不能为 0");
    check(d.seed != 0, "seed 不能为 0");
    check(d.radius > 0.0f && d.worldSize > 0.0f, "radius / world_size 必须为正");

    const float half = d.worldSize * 0.5f;
    auto inside = [&](const IslandPoint& p) {
        return std::fabs(p.x - d.center.x) <= half + 0.01f && std::fabs(p.z - d.center.z) <= half + 0.01f;
    };
    check(inside(d.dock), "dock 超出岛域");
    check(inside(d.spawn), "spawn 超出岛域");
    check(inside(d.summit), "summit 超出岛域");

    // 语义检查：出生点/山顶应在陆地半径内（码头可略出陆地）
    check(Dist2D(d.spawn.x, d.spawn.z, d.center.x, d.center.z) <= d.radius, "spawn 落在岛半径外");
    check(Dist2D(d.summit.x, d.summit.z, d.center.x, d.center.z) <= d.radius, "summit 落在岛半径外");

    // P2 V-19：出生点/码头的实际地形读数（取景调参用：出生点抬高后是否仍可站、码头水够不够吃水）
    if (m_terrain) {
        const SurfaceInfo sp = QuerySurface(d.spawn.x, d.spawn.z);
        const SurfaceInfo dk = QuerySurface(d.dock.x, d.dock.z);
        LogInfo("  出生点 (%.1f, %.1f) h=%.2f walkable=%d | 码头 (%.1f, %.1f) depth=%.2f（吃水 %.2f）",
                d.spawn.x, d.spawn.z, sp.height, sp.walkable ? 1 : 0, d.dock.x, d.dock.z, dk.depth,
                kBoatMinDepth);
    }

    for (const LandmarkDesc& lm : d.landmarks) {
        if (!inside(lm.pos)) {
            LogError("  自检失败: 地标 %s 超出岛域", lm.id.c_str());
            pass = false;
        }
    }

    // B-02 海图自检：若已烘焙，输出底图覆盖、陆地抽样一致率、地标像素误差
    if (m_mapBaked) {
        const IslandMapData* map = Map();
        LogInfo("── 海图（B-02）──");
        LogInfo("  底图 %ux%u / 迷雾 %ux%u / 覆盖范围 origin(%.1f, %.1f) span(%.1f, %.1f)", map->kMapRes, map->kMapRes,
                map->kFogRes, map->kFogRes, map->originX, map->originZ, map->spanX, map->spanZ);
        LogInfo("  地标 %u 个已写入图钉表", map->landmarkCount);
        // B-13：逐钉打印 kind 编码（0~7 = C 的标签表下标；8 = 未知 → 回退「地标」）
        for (uint32_t i = 0; i < map->landmarkCount; ++i) {
            const LandmarkPin& pin = map->landmarks[i];
            const char* lmId = (i < d.landmarks.size()) ? d.landmarks[i].id.c_str() : "?";
            const char* lmKind = (i < d.landmarks.size()) ? d.landmarks[i].kind.c_str() : "?";
            LogInfo("    图钉 %u %s [%s] kind=%u @(%.1f, %.1f)%s", i, lmId, lmKind, static_cast<unsigned>(pin.kind),
                    pin.x, pin.z, (pin.kind == kLandmarkKindUnknown) ? "（未知 kind，C 回退「地标」）" : "");
            if (pin.kind == kLandmarkKindUnknown) {
                LogWarn("  自检告警: 地标 %s 的 kind='%s' 未识别", lmId, lmKind);
            }
        }

        // 抽样一致率（底图陆地掩码 vs 地形实际高度场）
        // 注意：这里没有 Terrain 实例（DumpWorld 在 BuildIslandCpu 内调用时 Terrain 是局部变量），
        // 所以只输出烘焙后的结构正确性，抽样一致率由 MapBaker::Verify 提供（在 main.cpp 或后续 A 接线时调用）。
        // 检查：底图覆盖范围必须包含岛域
        const float halfSpanX = map->spanX * 0.5f;
        const float halfSpanZ = map->spanZ * 0.5f;
        const bool coversWorld = (map->originX <= d.center.x - half && map->originX + map->spanX >= d.center.x + half) &&
                                 (map->originZ <= d.center.z - half && map->originZ + map->spanZ >= d.center.z + half);
        check(coversWorld, "海图覆盖范围未完全包含岛域");

        // 检查：地标世界坐标必须落在底图像素范围内
        for (uint32_t i = 0; i < map->landmarkCount; ++i) {
            float px, py;
            m_mapBaker.WorldToPixel(map->landmarks[i].x, map->landmarks[i].z, px, py);
            const bool insideMap = px >= -0.5f && px < static_cast<float>(map->kMapRes) - 0.5f &&
                                   py >= -0.5f && py < static_cast<float>(map->kMapRes) - 0.5f;
            if (!insideMap) {
                LogError("  自检失败: 地标 %u 像素(%.1f, %.1f) 超出底图范围", i, px, py);
                pass = false;
            }
        }
        LogInfo("  海图自检 %s", coversWorld ? "通过" : "失败");
    }

    // B-06 交互物摘要
    if (!m_desc.interactables.empty()) {
        LogInfo("── 交互物（B-06）──");
        m_interact.LogSummary();
    }

    // B-09 收集物摘要（逐点打印高度/可走性，便于标定 ini 坐标）
    if (!m_desc.collectibles.empty()) {
        LogInfo("── 收集物（B-09）：%zu 个 / 已拾取 %u ──", m_desc.collectibles.size(), m_collectedCount);
        for (size_t i = 0; i < m_desc.collectibles.size(); ++i) {
            const CollectibleDesc& c = m_desc.collectibles[i];
            if (!inside(c.pos)) {
                LogError("  自检失败: 收集物 %s 超出岛域", c.id.c_str());
                pass = false;
            }
            if (m_terrain) {
                const SurfaceInfo s = QuerySurface(c.pos.x, c.pos.z);
                LogInfo("  [%zu] %s「%s」@(%.1f, %.1f) r=%.1f  h=%.2f walkable=%d%s", i, c.id.c_str(),
                        c.name.empty() ? c.id.c_str() : c.name.c_str(), c.pos.x, c.pos.z, c.radius, s.height,
                        s.walkable ? 1 : 0, s.height < 0.2f ? "（泡水！）" : "");
            } else {
                LogInfo("  [%zu] %s「%s」@(%.1f, %.1f) r=%.1f（terrain 未绑定，未校验高度）", i, c.id.c_str(),
                        c.name.empty() ? c.id.c_str() : c.name.c_str(), c.pos.x, c.pos.z, c.radius);
            }
        }
    }

    LogInfo("── --dump-world 结果: %s（地标 %zu 个）──", pass ? "PASS" : "FAIL", d.landmarks.size());
}

// ── P1 V-10：探索迷雾 + 地标发现 ──
uint32_t WorldRuntime::RevealFog(float wx, float wz, float radius) {
    if (!m_mapBaked) return 0;
    const uint32_t newly = m_mapBaker.RevealFog(wx, wz, radius, 0.0f, m_desc.center.x, m_desc.center.z);
    m_mapBaker.MarkLandmarksDiscovered(wx, wz, radius);
    return newly;
}

// ── P1 V-08/V-11：交互物当前世界位置 ──
//   B-10：带槽位的石块沿「起点→槽位」按推动进度插值（每档都在动）；
//         无槽位（旧数据）沿用 P1 兜底：Done 后沿「岛心方向」瞬移 kBlockPushDist。
void WorldRuntime::InteractableWorldPos(uint16_t idx, float& outX, float& outZ) const {
    outX = 0.0f;
    outZ = 0.0f;
    if (idx >= m_interact.Count()) return;
    const InteractableDesc& d = m_interact.Desc(idx);
    outX = d.x;
    outZ = d.z;
    if (d.kind != InteractKind::Push) return;
    if (m_interact.PushWorldPos(idx, outX, outZ)) return;   // B-10：有槽位
    if (m_interact.State(idx) == InteractState::Done) {
        const float dx = m_desc.center.x - d.x;
        const float dz = m_desc.center.z - d.z;
        const float len = std::sqrt(dx * dx + dz * dz);
        if (len > 1e-3f) {
            outX += dx / len * kBlockPushDist;
            outZ += dz / len * kBlockPushDist;
        }
    }
}

bool WorldRuntime::InJumpPit(float x, float z) const {
    for (const GullyDesc& g : m_desc.gullies) {
        const float ex = g.b.x - g.a.x, ez = g.b.z - g.a.z;
        const float l2 = ex * ex + ez * ez;
        if (l2 < 1e-6f) continue;
        const float rawT = ((x - g.a.x) * ex + (z - g.a.z) * ez) / l2;
        // 只看沟槽本体（两端端头 taper 之外是正常地形/缓坡，不做端帽扩张，避免沟口外侧平地误判掉沟）
        if (rawT < 0.03f || rawT > 0.97f) continue;
        const float px = g.a.x + ex * rawT, pz = g.a.z + ez * rawT;
        const float dx = x - px, dz = z - pz;
        // 沟槽核心区（半宽 + 0.15 m；跳台/桥面都在此范围外）
        const float rr = g.halfWidth + 0.15f;
        if (dx * dx + dz * dz <= rr * rr) return true;
    }
    return false;
}

bool WorldRuntime::BarrierOpen(const BarrierDesc& b) const {
    if (!b.unlockIdxValid || b.unlockIdx >= m_interact.Count()) return false;
    return m_interact.State(b.unlockIdx) == InteractState::Done;
}

bool WorldRuntime::CollidesInteractable(float x, float z, float radius) const {
    // 批次8：未解锁的机关门横挡路面（点到线段距离 < 门厚半宽 0.30 + 玩家半径）
    for (const BarrierDesc& bd : m_desc.barriers) {
        if (BarrierOpen(bd)) continue;
        const float ex = bd.b.x - bd.a.x, ez = bd.b.z - bd.a.z;
        const float l2 = ex * ex + ez * ez;
        float t = 0.0f;
        if (l2 > 1e-6f) t = ((x - bd.a.x) * ex + (z - bd.a.z) * ez) / l2;
        t = std::min(1.0f, std::max(0.0f, t));
        const float dx = x - (bd.a.x + ex * t), dz = z - (bd.a.z + ez * t);
        const float rr = 0.30f + radius;
        if (dx * dx + dz * dz < rr * rr) return true;
    }
    for (size_t i = 0; i < m_interact.Count(); ++i) {
        const uint16_t idx = static_cast<uint16_t>(i);
        const InteractableDesc& d = m_interact.Desc(idx);
        const InteractState st = m_interact.State(idx);
        float ox = d.x, oz = d.z;
        float r = kLanternBlockRadius;
        if (d.kind == InteractKind::Break) {
            if (st == InteractState::Done) continue;   // 已击碎：不再挡路
            r = kRockBlockRadius;
        } else if (d.kind == InteractKind::Push) {
            InteractableWorldPos(idx, ox, oz);
            r = kBlockBlockRadius;
        } else if (d.kind == InteractKind::Light) {
            r = kLanternBlockRadius;
        } else {
            continue;
        }
        const float dx = x - ox, dz = z - oz;
        const float rr = r + radius;
        if (dx * dx + dz * dz < rr * rr) return true;
    }
    return false;
}

bool WorldRuntime::CollidesJumpPad(float x, float z, float feetY, float stepAllow) const {
    // 台顶不高于「脚点 + stepAllow」时不挡：
    //   · 地面行走传 kStepHeight（0.45）：台阶差 ≤0.45 m 的平台可直接走上去（如桥 B 北侧与坡面差 0.40 m），
    //     更高才当墙（桥 A 抬升 0.50 m 必须跳上去）
    //   · 空中传 0.05：低于台顶 5 cm 以上时 footprint 是墙——从台侧下方漂不进台底
    // 按点判定、不扩玩家半径：扩 0.35 m 会在台缘外留一圈 0.35 m 宽的「侧壁带」，从台缘走下后
    //   每帧步长 0.07 m 走不出这圈带 → 原地卡死直到跳跃（--auto-walk 实机复测发现，已去掉扩边）。
    for (const JumpPadDesc& pad : m_desc.jumpPads) {
        if (pad.topY <= feetY + stepAllow) continue;
        const float dx = x - pad.pos.x;
        const float dz = z - pad.pos.z;
        const float c = std::cos(pad.yaw), s = std::sin(pad.yaw);
        const float lx = dx * c - dz * s;
        const float lz = dx * s + dz * c;
        if (std::fabs(lx) <= pad.halfX && std::fabs(lz) <= pad.halfZ) return true;
    }
    // 批次30：观景凉亭高台——台面与楼梯按实际支撑高度挡脚（只能从楼梯底端逐级走上去）
    for (const PavilionDesc& pv : m_desc.pavilions) {
        const float dx = x - pv.pos.x;
        const float dz = z - pv.pos.z;
        const float c = std::cos(pv.yaw), s = std::sin(pv.yaw);
        const float lx = dx * c - dz * s;
        const float lz = dx * s + dz * c;
        float h = -1e9f;
        if (std::fabs(lx) <= pv.halfW && std::fabs(lz) <= pv.halfD) {
            h = pv.floorY;
        } else if (std::fabs(lx) <= pv.stairHalfW && lz >= pv.halfD && lz <= pv.halfD + pv.stairLen) {
            const float t = 1.0f - (lz - pv.halfD) / pv.stairLen;   // 1=台缘，0=梯底
            h = pv.floorY - pv.rise * (1.0f - t);
        }
        if (h > feetY + stepAllow) return true;
    }
    return false;
}

SurfaceInfo WorldRuntime::QuerySurface(float x, float z) const {
    SurfaceInfo info = {};
    info.kind = SurfaceKind::Blocked;
    info.walkable = false;
    info.landing = false;
    info.height = 0.0f;
    info.depth = kSeaLevel;

    if (m_terrain == nullptr) {
        return info;   // 未绑定地形：全部不可站
    }

    const float h = m_terrain->HeightAt(x, z);
    info.height = h;
    info.depth = kSeaLevel - h;   // 正=水深，负=水上（海拔）

    // 坡度判定：法线 Y 分量越接近 1 越平
    const DirectX::XMFLOAT3 n = m_terrain->NormalAt(x, z);
    const float cosSlope = std::fabs(n.y);   // 法线与 +Y 的夹角余弦
    const float slopeDeg = std::acos(std::min(1.0f, std::max(-1.0f, cosSlope))) * 180.0f / 3.14159265f;
    const bool slopeOk = slopeDeg <= kMaxWalkSlopeDeg;

    // 水深判定：涉水深度不超 kPlayerWadeDepth；低于水面 0.9m 以上 = 淹没过深不可站
    const bool waterOk = (info.depth <= kPlayerWadeDepth);

    info.kind = (slopeOk && waterOk) ? SurfaceKind::Terrain : SurfaceKind::Blocked;
    info.walkable = slopeOk && waterOk;

    // 靠岸（landing）：潮间带——水深在 [0, kBoatMinDepth + 0.5] 之间（船能靠、人能上下），且坡度可站
    // 注意：水深越浅越靠岸；船底吃水 0.9m，所以 depth 在 [0, 1.4] 之间 = 船能贴岸且人能从船上走到浅滩
    // 坡度阈值对 landing 放宽到 kMaxWalkSlopeDeg（人走下船的坡度容忍），与 walkable 一致
    const bool intertidal = (info.depth >= 0.0f) && (info.depth <= kBoatMinDepth + 0.5f);
    info.landing = intertidal && slopeOk;

    // ── 批次2：跳跃平台覆盖层（断桥桥面 / 跳台石台）──
    //   采样点落在 footprint（局部 2·halfX × 2·halfZ，yaw 旋转）内且顶面高于地形 → 站上台顶：
    //   顶面平（视为可走），台缘到地面的台阶差 > kStepHeight 由角色控制器挡住 → 必须跳上去。
    //   kind 按契约既有枚举：deck → Bridge、step → Stair（GameContract 冻结不改）。
    for (const JumpPadDesc& pad : m_desc.jumpPads) {
        const float dx = x - pad.pos.x;
        const float dz = z - pad.pos.z;
        if (dx * dx + dz * dz > (pad.halfX * pad.halfX + pad.halfZ * pad.halfZ) * 1.01f) continue;   // 粗筛
        const float c = std::cos(pad.yaw), s = std::sin(pad.yaw);
        const float lx = dx * c - dz * s;   // 局部 +x（right = (cos yaw, -sin yaw) 点积）
        const float lz = dx * s + dz * c;   // 局部 +z（forward = (sin yaw, cos yaw) 点积）
        if (std::fabs(lx) <= pad.halfX && std::fabs(lz) <= pad.halfZ && pad.topY > info.height) {
            info.height = pad.topY;
            info.depth = kSeaLevel - pad.topY;
            info.kind = (pad.kind == "deck") ? SurfaceKind::Bridge : SurfaceKind::Stair;
            info.walkable = true;
            info.landing = false;
        }
    }
    // 批次30：观景凉亭覆盖层——台面平顶 + 正前方楼梯坡道（逐级高度线性升高，可徒步走上台）
    for (const PavilionDesc& pv : m_desc.pavilions) {
        const float dx = x - pv.pos.x;
        const float dz = z - pv.pos.z;
        if (dx * dx + dz * dz > (pv.halfW + pv.stairLen + 1.0f) * (pv.halfW + pv.stairLen + 1.0f)) continue;
        const float c = std::cos(pv.yaw), s = std::sin(pv.yaw);
        const float lx = dx * c - dz * s;
        const float lz = dx * s + dz * c;
        float h = -1e9f;
        if (std::fabs(lx) <= pv.halfW && std::fabs(lz) <= pv.halfD) {
            h = pv.floorY;
        } else if (std::fabs(lx) <= pv.stairHalfW && lz >= pv.halfD && lz <= pv.halfD + pv.stairLen) {
            const float t = 1.0f - (lz - pv.halfD) / pv.stairLen;
            h = pv.floorY - pv.rise * (1.0f - t);
        }
        if (h > info.height) {
            info.height = h;
            info.depth = kSeaLevel - h;
            info.kind = SurfaceKind::Stair;
            info.walkable = true;
            info.landing = false;
        }
    }

    (void)slopeDeg;   // 调试期保留，后续可加进 SurfaceInfo 日志

    return info;
}

bool WorldRuntime::FindWalkableSpawn(float& outX, float& outZ) const {
    if (m_terrain == nullptr) return false;

    const float cx = m_desc.dock.x;
    const float cz = m_desc.dock.z;
    const float rMin = 2.0f;
    const float rMax = 30.0f;
    const float step = 0.5f;

    // 方案 A（用户抉择 2026-12-25）：找「干燥沙滩」——玩家出生在干沙滩上，船停在身后海里。
    //   height ∈ [0.2, 1.5]：干燥或仅被浪花打湿的沙滩（刚出水面但不淹脚）
    //   注意：spawn 是出生点，**不查 walkable**——沙滩带往往是 1~2m 窄条，法线朝海倾斜导致
    //         坡度 > 38°（被契约判 Blocked），但玩家站在上面是合理的；走路/贴坡由路线 A 的
    //         角色控制器（kStepHeight/kMaxWalkSlopeDeg）运行时解决。spawn 只要不泡水/不悬空。
    auto isDryBeach = [](const SurfaceInfo& s) {
        return s.height >= 0.2f && s.height <= 1.5f;
    };

    float bestDist = 1e9f;
    bool found = false;

    // 环形扫描：从 rMin 到 rMax，步长 0.5m；角度步长按 0.5m 弧长换算
    for (float r = rMin; r <= rMax + 0.001f; r += step) {
        const float angStep = (r > 0.001f) ? step / r : 0.2f;
        bool foundOnThisRing = false;
        for (float a = 0.0f; a < 6.2831853f; a += angStep) {
            const float x = cx + std::cos(a) * r;
            const float z = cz + std::sin(a) * r;
            const SurfaceInfo s = QuerySurface(x, z);
            if (isDryBeach(s)) {
                const float d = Dist2D(x, z, cx, cz);
                if (d < bestDist) {
                    bestDist = d;
                    outX = x;
                    outZ = z;
                    found = true;
                    foundOnThisRing = true;
                }
            }
        }
        if (foundOnThisRing) {
            // 已经在当前半径环上找到干燥沙滩——不用再往外扫（最近原则）
            break;
        }
    }
    return found;
}

// ── P2 V-18：走路可达性 + 岩石挡路（--verify-route 扩展）──
//   之前的路线校验是「沿直线每 10 m 抽样、陆地覆盖率 ≥ 50%」——只能说明两点之间没有被整段水隔开，
//   不能说明玩家真能走过去（能不能绕过悬崖/深水、岩石是否真的在必经之路上）。这里把地形按
//   QuerySurface 口径（高度 ≥ 0.2 m 且可走）栅格化成 2 m 网格，8 邻接 BFS 求真实可达域：
//     · spawn 必须走得到：山顶 / 3 个交互物 / 8 个收集点 / 推块槽位 / 上船点
//     · 岩石必须落在 spawn→山顶主路径 3 m 内（否则玩家可以不碰它就上山，「击碎岩石」目标形同虚设）
//     · 顺带报告岩石的绕行成本与主路径上最窄的几处走廊（改关卡数据时用来挑「堵路」位置）
//   网格口径只在离线自检里用，运行时行走仍是逐帧 QuerySurface，不改任何玩法数值。
void WorldRuntime::VerifyRouteWalkability(bool& pass) const {
    if (m_terrain == nullptr) {
        LogWarn("  可达性未校验（terrain 未绑定）");
        return;
    }
    const IslandDesc& d = m_desc;
    constexpr float kCell = 2.0f;
    const float half = d.worldSize * 0.5f;
    const int n = std::max(4, static_cast<int>(d.worldSize / kCell));
    const int total = n * n;
    const float originX = d.center.x - half;
    const float originZ = d.center.z - half;

    auto idxOf = [&](int ix, int iz) { return iz * n + ix; };
    auto cellOf = [&](float x, float z, int& ix, int& iz) {
        ix = static_cast<int>(std::floor((x - originX) / kCell));
        iz = static_cast<int>(std::floor((z - originZ) / kCell));
        return ix >= 0 && iz >= 0 && ix < n && iz < n;
    };
    auto centerOf = [&](int ix, int iz, float& x, float& z) {
        x = originX + (ix + 0.5f) * kCell;
        z = originZ + (iz + 0.5f) * kCell;
    };
    auto walkableAt = [&](float x, float z) {
        const SurfaceInfo s = QuerySurface(x, z);
        return s.height >= 0.2f && s.walkable;
    };

    // 栅格化（可走 = 陆地上、坡度/水深都在玩家行走口径内）
    std::vector<uint8_t> walk(static_cast<size_t>(total), 0);
    for (int iz = 0; iz < n; ++iz) {
        for (int ix = 0; ix < n; ++ix) {
            float x = 0.0f, z = 0.0f;
            centerOf(ix, iz, x, z);
            walk[idxOf(ix, iz)] = walkableAt(x, z) ? 1 : 0;
        }
    }
    const size_t walkCells = static_cast<size_t>(std::count(walk.begin(), walk.end(), static_cast<uint8_t>(1)));
    if (walkCells == 0) {
        LogError("  FAIL: 2 m 网格没有任何可走格（地形/QuerySurface 口径异常）");
        pass = false;
        return;
    }

    // 8 邻接 BFS（斜向不许穿墙角）；blocked 非空时为「把岩石算成障碍」的版本
    auto flood = [&](int start, const std::vector<uint8_t>& blocked, std::vector<int>* parent) {
        std::vector<int> dist(static_cast<size_t>(total), -1);
        if (start < 0 || start >= total || !walk[start] || blocked[start]) return dist;
        std::vector<int> queue;
        queue.reserve(static_cast<size_t>(total));
        queue.push_back(start);
        dist[start] = 0;
        if (parent) parent->assign(static_cast<size_t>(total), -1);
        static const int kDirs[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
        for (size_t head = 0; head < queue.size(); ++head) {
            const int cur = queue[head];
            const int cx = cur % n, cz = cur / n;
            for (const auto& dir : kDirs) {
                const int ax = cx + dir[0], az = cz + dir[1];
                if (ax < 0 || az < 0 || ax >= n || az >= n) continue;
                const int ai = idxOf(ax, az);
                if (!walk[ai] || blocked[ai] || dist[ai] >= 0) continue;
                if (dir[0] != 0 && dir[1] != 0 &&
                    (!walk[idxOf(cx + dir[0], cz)] || !walk[idxOf(cx, cz + dir[1])])) {
                    continue;   // 斜向穿墙角
                }
                dist[ai] = dist[cur] + 1;
                if (parent) (*parent)[ai] = cur;
                queue.push_back(ai);
            }
        }
        return dist;
    };

    // 离某点最近的可走格（用于起点；半径上限 8 m）
    auto nearestWalkable = [&](float x, float z, float maxDist) {
        int ix = 0, iz = 0;
        if (!cellOf(x, z, ix, iz)) return -1;
        int best = -1;
        float bestD = maxDist + 1e-3f;
        const int rc = static_cast<int>(std::ceil(maxDist / kCell));
        for (int dz = -rc; dz <= rc; ++dz) {
            for (int dx = -rc; dx <= rc; ++dx) {
                const int ax = ix + dx, az = iz + dz;
                if (ax < 0 || az < 0 || ax >= n || az >= n) continue;
                const int ai = idxOf(ax, az);
                if (!walk[ai]) continue;
                float cx = 0.0f, cz = 0.0f;
                centerOf(ax, az, cx, cz);
                const float dd = Dist2D(cx, cz, x, z);
                if (dd <= maxDist && dd < bestD) {
                    bestD = dd;
                    best = ai;
                }
            }
        }
        return best;
    };
    auto nearestReachable = [&](float x, float z, float maxDist, const std::vector<int>& dist) {
        int ix = 0, iz = 0;
        if (!cellOf(x, z, ix, iz)) return -1;
        int best = -1;
        float bestD = maxDist + 1e-3f;
        const int rc = static_cast<int>(std::ceil(maxDist / kCell));
        for (int dz = -rc; dz <= rc; ++dz) {
            for (int dx = -rc; dx <= rc; ++dx) {
                const int ax = ix + dx, az = iz + dz;
                if (ax < 0 || az < 0 || ax >= n || az >= n) continue;
                const int ai = idxOf(ax, az);
                if (dist[ai] < 0) continue;
                float cx = 0.0f, cz = 0.0f;
                centerOf(ax, az, cx, cz);
                const float dd = Dist2D(cx, cz, x, z);
                if (dd <= maxDist && dd < bestD) {
                    bestD = dd;
                    best = ai;
                }
            }
        }
        return best;
    };

    const std::vector<uint8_t> none(static_cast<size_t>(total), 0);
    const int startCell = nearestWalkable(d.spawn.x, d.spawn.z, 8.0f);
    if (startCell < 0) {
        LogError("  FAIL: 出生点 (%.1f, %.1f) 周围 8 m 内没有可走格", d.spawn.x, d.spawn.z);
        pass = false;
        return;
    }
    std::vector<int> parent;
    const std::vector<int> dist = flood(startCell, none, &parent);
    LogInfo("  可达性网格：%d×%d（%.0f m 格），可走格 %zu 个，spawn 可达 %d 格", n, n, kCell, walkCells,
            static_cast<int>(std::count_if(dist.begin(), dist.end(), [](int v) { return v >= 0; })));

    auto requireReach = [&](const std::string& what, float x, float z, float reach) {
        if (nearestReachable(x, z, reach, dist) < 0) {
            LogError("  FAIL: %s @(%.1f, %.1f) 从出生点走不到（%.1f m 内无可达可走格）", what.c_str(), x, z, reach);
            pass = false;
            return false;
        }
        return true;
    };

    // 1) 关键点可达：山顶 / 交互物 / 收集物 / 推块槽位
    const int summitCell = nearestReachable(d.summit.x, d.summit.z, std::max(d.summitRadius, kCell), dist);
    if (summitCell < 0) {
        LogError("  FAIL: 山顶 (%.1f, %.1f) 从出生点走不到（登顶目标无法完成）", d.summit.x, d.summit.z);
        pass = false;
    }
    for (const InteractableDesc& item : d.interactables) {
        requireReach("交互物 " + item.id, item.x, item.z, std::max(item.interactRadius, kCell));
    }
    for (const CollectibleDesc& c : d.collectibles) {
        requireReach("收集物 " + c.id, c.pos.x, c.pos.z, std::max(c.radius, kCell));
    }
    int pushSlotOk = 0, pushSlotTotal = 0;
    for (const InteractableDesc& item : d.interactables) {
        if (item.kind != InteractKind::Push || !item.hasTarget) continue;
        ++pushSlotTotal;
        if (requireReach("推块槽位 " + item.id, item.targetX, item.targetZ, 1.5f)) ++pushSlotOk;
    }
    if (pushSlotTotal > 0) {
        LogInfo("  可达性：山顶 %s / 交互物 %d 个 / 收集点 %zu 个 / 推块槽位 %d/%d", summitCell >= 0 ? "OK" : "FAIL",
                static_cast<int>(d.interactables.size()), d.collectibles.size(), pushSlotOk, pushSlotTotal);
    }

    // 2) 上船点：船（dock）周围 kBoardRadius 内必须有「走得到 + 不会触发落水」的格子。
    //    V-19 把出生点从 (-22,149) 后撤到 (-22,143) 后，出生瞬间不再在上船半径内——这里确认
    //    「只是多走几步」，浅滩上确实存在能上船的位置（水深 ≤ kFallDepthIn，走过去不会被 FallGuard 判定落水）。
    {
        int ix = 0, iz = 0;
        int bestCell = -1;
        float bestDist = kBoardRadius + 1e-3f;
        if (cellOf(d.dock.x, d.dock.z, ix, iz)) {
            const int rc = static_cast<int>(std::ceil(kBoardRadius / kCell));
            for (int dz = -rc; dz <= rc; ++dz) {
                for (int dx = -rc; dx <= rc; ++dx) {
                    const int ax = ix + dx, az = iz + dz;
                    if (ax < 0 || az < 0 || ax >= n || az >= n) continue;
                    const int ai = idxOf(ax, az);
                    if (dist[ai] < 0) continue;   // 走不到
                    float cx = 0.0f, cz = 0.0f;
                    centerOf(ax, az, cx, cz);
                    const float dd = Dist2D(cx, cz, d.dock.x, d.dock.z);
                    const SurfaceInfo s = QuerySurface(cx, cz);
                    if (dd > kBoardRadius || s.depth > kFallDepthIn) continue;
                    if (dd < bestDist) {
                        bestDist = dd;
                        bestCell = ai;
                    }
                }
            }
        }
        if (bestCell < 0) {
            LogError("  FAIL: 码头 (%.1f, %.1f) 周围 %.1f m 内没有「走得到且水深 ≤ %.2f m」的上船点（上不了船）",
                     d.dock.x, d.dock.z, kBoardRadius, kFallDepthIn);
            pass = false;
        } else {
            float cx = 0.0f, cz = 0.0f;
            centerOf(bestCell % n, bestCell / n, cx, cz);
            LogInfo("  上船点：(%.1f, %.1f) 距船 %.2f m / 水深 %.2f m（从出生点走得到；出生点距船 %.2f m，需走一段浅滩）",
                    cx, cz, bestDist, QuerySurface(cx, cz).depth,
                    Dist2D(d.spawn.x, d.spawn.z, d.dock.x, d.dock.z));
        }
    }

    // 3) 岩石「堵路」：主路径（spawn→山顶 BFS 最短路）必须经过岩石 3 m 内，
    //    再量岩石所在处的可走走廊宽度——岩石碰撞直径 + 玩家直径 ≈ 2.6 m，走廊比它窄才算真堵死。
    if (summitCell >= 0) {
        std::vector<int> path;
        for (int cur = summitCell; cur >= 0; cur = parent[cur]) path.push_back(cur);
        std::reverse(path.begin(), path.end());

        // 走廊宽度：从 (x,z) 沿 dir 的法线两侧各探到不可走为止（0.5 m 精度，单侧上限 12 m）
        auto corridorWidth = [&](float x, float z, float dirX, float dirZ) {
            const float perpX = -dirZ, perpZ = dirX;
            float width = 0.0f;
            for (int side = -1; side <= 1; side += 2) {
                for (float t = 0.5f; t <= 12.0f; t += 0.5f) {
                    const float sx = x + perpX * t * static_cast<float>(side);
                    const float sz = z + perpZ * t * static_cast<float>(side);
                    if (!walkableAt(sx, sz)) break;
                    width += 0.5f;
                }
            }
            return width;
        };

        // 点到路径折线的最近距离 + 沿途方向（量走廊用）
        struct PathProbe { float dist; float dirX, dirZ; };
        auto probePath = [&](float x, float z) {
            PathProbe best{1e9f, 0.0f, 1.0f};
            for (size_t i = 0; i + 1 < path.size(); ++i) {
                float ax = 0.0f, az = 0.0f, bx = 0.0f, bz = 0.0f;
                centerOf(path[i] % n, path[i] / n, ax, az);
                centerOf(path[i + 1] % n, path[i + 1] / n, bx, bz);
                const float vx = bx - ax, vz = bz - az;
                const float len2 = vx * vx + vz * vz;
                float t = 0.0f;
                if (len2 > 1e-6f) t = ((x - ax) * vx + (z - az) * vz) / len2;
                t = std::min(1.0f, std::max(0.0f, t));
                const float dd = Dist2D(x, z, ax + vx * t, az + vz * t);
                if (dd < best.dist) {
                    const float len = std::sqrt(len2);
                    best.dist = dd;
                    if (len > 1e-3f) {
                        best.dirX = vx / len;
                        best.dirZ = vz / len;
                    }
                }
            }
            return best;
        };

        const float rockGrip = 2.0f * (kRockBlockRadius + kPlayerRadius);   // 2.6 m
        for (const InteractableDesc& item : d.interactables) {
            if (item.kind != InteractKind::Break) continue;
            const PathProbe probe = probePath(item.x, item.z);
            if (probe.dist > kRockOnPathDist) {
                LogError("  FAIL: 岩石 %s 距主路径 %.1f m > %.1f m（玩家可以不碰到它直接上山，"
                         "「击碎岩石」目标形同虚设——把岩石挪到主路径走廊上）",
                         item.id.c_str(), probe.dist, kRockOnPathDist);
                pass = false;
            }
            const float width = corridorWidth(item.x, item.z, probe.dirX, probe.dirZ);
            if (width <= rockGrip) {
                LogInfo("  岩石 %s：距主路径 %.1f m，所在走廊 %.1f m ≤ %.1f m（岩石+玩家直径）→ 堵死隘口，"
                        "必须击碎才能上山", item.id.c_str(), probe.dist, width, rockGrip);
            } else {
                LogWarn("  岩石 %s：距主路径 %.1f m，所在走廊 %.1f m > %.1f m → 可从旁边绕过去"
                        "（想做成硬堵路，把岩石挪到更窄的走廊）", item.id.c_str(), probe.dist, width, rockGrip);
            }
        }
        // 批次7：推块门——必须落在主线折线（guide）走廊上且「推块+玩家直径」比所在走廊宽（真堵路）。
        //   用主线折线而不是 BFS 最短路：推块/石缝本身会把 2 m 网格最短路挤到旁边山坡，用最短路会误判。
        auto probeGuide = [&](float x, float z) {
            PathProbe best{1e9f, 0.0f, 1.0f};
            for (size_t i = 0; i + 1 < d.guide.path.size(); ++i) {
                const float ax = d.guide.path[i].x, az = d.guide.path[i].z;
                const float bx = d.guide.path[i + 1].x, bz = d.guide.path[i + 1].z;
                const float vx = bx - ax, vz = bz - az;
                const float len2 = vx * vx + vz * vz;
                float t = 0.0f;
                if (len2 > 1e-6f) t = ((x - ax) * vx + (z - az) * vz) / len2;
                t = std::min(1.0f, std::max(0.0f, t));
                const float dd = Dist2D(x, z, ax + vx * t, az + vz * t);
                if (dd < best.dist) {
                    const float len = std::sqrt(len2);
                    best.dist = dd;
                    if (len > 1e-3f) {
                        best.dirX = vx / len;
                        best.dirZ = vz / len;
                    }
                }
            }
            return best;
        };
        const float blockGrip = 2.0f * (kBlockBlockRadius + kPlayerRadius);
        for (const InteractableDesc& item : d.interactables) {
            if (item.kind != InteractKind::Push) continue;
            const PathProbe probe = probeGuide(item.x, item.z);
            if (probe.dist > kRockOnPathDist) {
                LogError("  FAIL: 推块 %s 距主线折线 %.1f m > %.1f m（玩家可以无视它走过去，推块门形同虚设）",
                         item.id.c_str(), probe.dist, kRockOnPathDist);
                pass = false;
            }
            const float width = corridorWidth(item.x, item.z, probe.dirX, probe.dirZ);
            if (width <= blockGrip) {
                LogInfo("  推块 %s：距主线折线 %.1f m，所在走廊 %.1f m ≤ %.1f m（推块+玩家直径）→ 堵死参道，"
                        "必须推离才能通过", item.id.c_str(), probe.dist, width, blockGrip);
            } else {
                // 批次7：西脊这一段是开阔山坡（2 m 网格可走带宽），推块只能堵住主线踏面（keepNarrow 窄槽 ≈2.5 m，
                //   推块直径 1.84 m 几乎占满）；且门链仍要求把推块推入槽位才算完成，绕行山坡不能推进流程。
                LogInfo("  推块 %s：距主线折线 %.1f m，主线踏面窄槽内被 1.84 m 石块堵住（两侧山坡开阔带 %.1f m 可绕行；"
                        "五门链仍要求推入槽位）", item.id.c_str(), probe.dist, width);
            }
        }

        // 3b) 批次7：断崖地裂（主线「必过简单跳」的地形依托）——
        //     沟底必须比桥面低 >1.5 m，桥面两块桥板之间必须是可跳缺口（中心距 ≤5 m、缺口 ≥1.4 m）。
        for (const GullyDesc& g : d.gullies) {
            const float mx = (g.a.x + g.b.x) * 0.5f, mz = (g.a.z + g.b.z) * 0.5f;
            const float hMid = m_terrain ? m_terrain->HeightAt(mx, mz) : 0.0f;
            const JumpPadDesc* closest[2] = {nullptr, nullptr};
            float nearD[2] = {1e9f, 1e9f};
            for (const JumpPadDesc& pad : d.jumpPads) {
                if (pad.kind != "deck") continue;
                const float dd = Dist2D(pad.pos.x, pad.pos.z, mx, mz);
                if (dd < nearD[0]) {
                    nearD[1] = nearD[0];
                    closest[1] = closest[0];
                    nearD[0] = dd;
                    closest[0] = &pad;
                } else if (dd < nearD[1]) {
                    nearD[1] = dd;
                    closest[1] = &pad;
                }
            }
            if (closest[0] == nullptr || nearD[0] > 8.0f) {
                // 批次7：无桥板的地裂 = 推块门「石梁」两侧下切（非断桥），只统计下切深度
                if (m_terrain) {
                    const float hCenter = m_terrain->HeightAt(mx, mz);
                    LogInfo("  地裂 %s @(%.1f, %.1f)：石梁两侧下切（沟底 %.2f m，无桥板 — 属推块门石梁）", g.id.c_str(), mx,
                            mz, hCenter);
                }
                continue;
            }
            if (closest[1] == nullptr || nearD[1] > 8.0f) {
                LogError("  FAIL: 断崖地裂 %s @(%.1f, %.1f) 附近只有一块桥板（deck）— 断桥必须成对",
                         g.id.c_str(), mx, mz);
                pass = false;
                continue;
            }
            const JumpPadDesc& pa = *closest[0];
            const JumpPadDesc& pb = *closest[1];
            const float centerDist = Dist2D(pa.pos.x, pa.pos.z, pb.pos.x, pb.pos.z);
            const float gap = centerDist - pa.halfZ - pb.halfZ;
            if (m_terrain) {
                const float deckTop = std::min(pa.topY, pb.topY);
                const float drop = deckTop - hMid;
                if (drop < 1.5f) {
                    LogError("  FAIL: 断崖地裂 %s 沟底(%.2f) 仅比桥面(%.2f) 低 %.2f m < 1.5 m（地形没切下去，可以走着过）",
                             g.id.c_str(), hMid, deckTop, drop);
                    pass = false;
                } else {
                    LogInfo("  断崖地裂 %s：沟底 %.2f / 桥面 %.2f → 下切 %.2f m；桥板缺口 %.2f m（中心距 %.2f m）"
                            "→ 必须跳桥板", g.id.c_str(), hMid, deckTop, drop, gap, centerDist);
                }
            }
            if (gap < 1.4f || gap > 4.2f) {
                LogError("  FAIL: 断桥缺口 %.2f m 不在可跳范围 1.4~4.2 m（太窄不用跳 / 太宽跳不过）", gap);
                pass = false;
            }
        }

        // 3c) 批次7：主线线性——[guide] 必须是从出生点到山顶的单向主线（≤320 m，取消大回环），
        //     且 [route] flow 的五门沿主线弧长严格递增（不能出现「后面才该做的门跑到前面」）。
        if (d.guide.path.size() >= 2) {
            float total = 0.0f;
            for (size_t i = 0; i + 1 < d.guide.path.size(); ++i) {
                total += Dist2D(d.guide.path[i].x, d.guide.path[i].z, d.guide.path[i + 1].x, d.guide.path[i + 1].z);
            }
            LogInfo("  主线折线：%zu 顶点 / %.1f m（线性目标 ≤320 m）", d.guide.path.size(), total);
            if (total > 320.0f) {
                LogError("  FAIL: 主线长度 %.1f m > 320 m（疑似大回环/绕远，破坏线性）", total);
                pass = false;
            }
            auto arcOf = [&](float x, float z) {
                float best = 0.0f, bestD = 1e9f, acc = 0.0f;
                for (size_t i = 0; i + 1 < d.guide.path.size(); ++i) {
                    const IslandPoint& a = d.guide.path[i];
                    const IslandPoint& b = d.guide.path[i + 1];
                    const float vx = b.x - a.x, vz = b.z - a.z;
                    const float len2 = vx * vx + vz * vz;
                    const float len = std::sqrt(len2);
                    float t = 0.0f;
                    if (len2 > 1e-6f) t = ((x - a.x) * vx + (z - a.z) * vz) / len2;
                    t = std::min(1.0f, std::max(0.0f, t));
                    const float dd = Dist2D(x, z, a.x + vx * t, a.z + vz * t);
                    if (dd < bestD) {
                        bestD = dd;
                        best = acc + t * len;
                    }
                    acc += len;
                }
                return best;
            };
            float lastArc = -1.0f;
            for (const std::string& gid : d.flowOrder) {
                const InteractableDesc* gate = nullptr;
                for (const InteractableDesc& item : d.interactables) {
                    if (item.id == gid) {
                        gate = &item;
                        break;
                    }
                }
                if (!gate) continue;
                const float arc = arcOf(gate->x, gate->z);
                if (arc < lastArc) {
                    LogError("  FAIL: 门 %s 的主线弧长 %.1f m 小于前一门 %.1f m（门序与主线推进方向不一致）",
                             gid.c_str(), arc, lastArc);
                    pass = false;
                }
                lastArc = arc;
            }

            // 3d) 批次8：推块机关门（参道石门）——unlock_by 必须是 Push 交互物、带槽位；
            //     门心贴主线（≤1.5 m）、门宽 ≥4 m（能横挡踏面）；门心弧长必须落在推块槽位之后且在山顶之前
            //     （推块入槽前挡路、入槽后沉下让路）。
            auto distGuide = [&](float x, float z) {
                float best = 1e9f;
                for (size_t i = 0; i + 1 < d.guide.path.size(); ++i) {
                    const float ax = d.guide.path[i].x, az = d.guide.path[i].z;
                    const float vx = d.guide.path[i + 1].x - ax, vz = d.guide.path[i + 1].z - az;
                    const float l2 = vx * vx + vz * vz;
                    float t = 0.0f;
                    if (l2 > 1e-6f) t = ((x - ax) * vx + (z - az) * vz) / l2;
                    t = std::min(1.0f, std::max(0.0f, t));
                    best = std::min(best, Dist2D(x, z, ax + vx * t, az + vz * t));
                }
                return best;
            };
            for (const BarrierDesc& bd : d.barriers) {
                const float mx = (bd.a.x + bd.b.x) * 0.5f, mz = (bd.a.z + bd.b.z) * 0.5f;
                const float width = Dist2D(bd.a.x, bd.a.z, bd.b.x, bd.b.z);
                const float arc = arcOf(mx, mz);
                const InteractableDesc* unlock = nullptr;
                for (const InteractableDesc& item : d.interactables) {
                    if (item.id == bd.unlockBy) {
                        unlock = &item;
                        break;
                    }
                }
                bool bdOk = true;
                if (unlock == nullptr || unlock->kind != InteractKind::Push || !unlock->hasTarget) {
                    LogError("  FAIL: 机关门 %s 的 unlock_by=%s 不是带槽位的推块（解锁条件无效）", bd.id.c_str(),
                             bd.unlockBy.c_str());
                    bdOk = false;
                }
                if (width < 4.0f) {
                    LogError("  FAIL: 机关门 %s 门宽 %.1f m < 4 m（挡不住主线踏面）", bd.id.c_str(), width);
                    bdOk = false;
                }
                if (bd.sideBlock) {
                    // 批次28：支线防漏石障——不在主线上，只校验解锁有效 + 宽度足够封住捷径
                    if (width < 6.0f) {
                        LogError("  FAIL: 支线石障 %s 宽 %.1f m < 6 m（封不住支线↔主线捷径）", bd.id.c_str(), width);
                        bdOk = false;
                    } else if (bdOk) {
                        LogInfo("  支线防漏石障 %s：@(%.1f, %.1f) 宽 %.1f m 高 %.1f m，由 %s 入槽解锁（封堵支线绕行主线，不挡主线）",
                                bd.id.c_str(), mx, mz, width, bd.height, bd.unlockBy.c_str());
                    }
                } else if (distGuide(mx, mz) > 1.5f) {
                    LogError("  FAIL: 机关门 %s 门心 (%.1f, %.1f) 距主线 %.1f m > 1.5 m（没有横挡在主线上）", bd.id.c_str(),
                             mx, mz, distGuide(mx, mz));
                    bdOk = false;
                }
                if (!bd.sideBlock && unlock && unlock->hasTarget) {
                    const float slotArc = arcOf(unlock->targetX, unlock->targetZ);
                    if (arc <= slotArc + 1.0f) {
                        LogError("  FAIL: 机关门 %s 弧长 %.1f m 不在推块槽位弧长 %.1f m 之后（石块还没推到槽位门就开了）",
                                 bd.id.c_str(), arc, slotArc);
                        bdOk = false;
                    } else if (bdOk) {
                        LogInfo("  推块机关门 %s：横挡主线 (%.1f, %.1f) 弧长 %.1f m（槽位 %.1f m 之后 +%.1f m），"
                                "门宽 %.1f m 高 %.1f m，由 %s 入槽解锁 → 入槽前挡路 / 入槽后沉下让路",
                                bd.id.c_str(), mx, mz, arc, slotArc, arc - slotArc, width, bd.height, bd.unlockBy.c_str());
                    }
                }
                if (!bdOk) pass = false;
            }
        }

        // 批次31：观景凉亭地基断言——占地地形不得穿出台面、楼梯底端须贴地（否则 FAIL）
        if (m_terrain != nullptr) {
            for (const PavilionDesc& pv : d.pavilions) {
                const float c = std::cos(pv.yaw), s = std::sin(pv.yaw);
                float maxH = -1e9f;
                for (int ix = -2; ix <= 2; ++ix) {
                    for (int iz = -2; iz <= 2; ++iz) {
                        const float lx = pv.halfW * static_cast<float>(ix) / 2.0f;
                        const float lz = pv.halfD * static_cast<float>(iz) / 2.0f;
                        const float wx = pv.pos.x + lx * c + lz * s;
                        const float wz = pv.pos.z - lx * s + lz * c;
                        maxH = std::max(maxH, m_terrain->HeightAt(wx, wz));
                    }
                }
                const float fx = s, fz = c;
                const float botH = m_terrain->HeightAt(pv.pos.x + fx * (pv.halfD + pv.stairLen),
                                                       pv.pos.z + fz * (pv.halfD + pv.stairLen));
                const float clearance = pv.floorY - maxH;
                const float stairGap = std::fabs(botH - pv.baseY);
                bool pvOk = true;
                if (clearance < 0.10f) {
                    LogError("  FAIL: 观景凉亭 %s 占地地形最高 %.2f 已穿出台面 %.2f（余量 %.2f m）", pv.id.c_str(),
                             maxH, pv.floorY, clearance);
                    pvOk = false;
                }
                if (stairGap > 0.45f) {
                    LogError("  FAIL: 观景凉亭 %s 楼梯底端离地 %.2f m > 0.45 m", pv.id.c_str(), stairGap);
                    pvOk = false;
                }
                if (pvOk) {
                    LogInfo("  观景凉亭 %s @(%.1f, %.1f)：台面 %.2f，占地地形最高 %.2f（余量 %.2f m），楼梯底端贴地（误差 %.2f m）",
                            pv.id.c_str(), pv.pos.x, pv.pos.z, pv.floorY, maxH, clearance, stairGap);
                } else {
                    pass = false;
                }
            }
        }

        // 主路径最窄的几处走廊（改数据时的候选「堵路」位置）：沿路径每 4 m 取一点量走廊宽度
        struct Choke { float width, x, z; };
        std::vector<Choke> chokes;
        for (size_t i = 1; i + 1 < path.size(); i += 2) {
            float px = 0.0f, pz = 0.0f, nx2 = 0.0f, nz2 = 0.0f;
            centerOf(path[i] % n, path[i] / n, px, pz);
            centerOf(path[i + 1] % n, path[i + 1] / n, nx2, nz2);
            float dx = nx2 - px, dz = nz2 - pz;
            const float len = std::sqrt(dx * dx + dz * dz);
            if (len < 1e-3f) continue;
            dx /= len;
            dz /= len;
            chokes.push_back({corridorWidth(px, pz, dx, dz), px, pz});
        }
        std::sort(chokes.begin(), chokes.end(), [](const Choke& a, const Choke& b) { return a.width < b.width; });
        std::vector<Choke> picked;
        for (const Choke& c : chokes) {
            bool farEnough = true;
            for (const Choke& p : picked) {
                if (Dist2D(c.x, c.z, p.x, p.z) < 12.0f) farEnough = false;
            }
            if (farEnough) picked.push_back(c);
            if (picked.size() >= 3) break;
        }
        for (const Choke& c : picked) {
            LogInfo("  主路径窄处候选：(%.1f, %.1f) 可走宽度 ≈ %.1f m", c.x, c.z, c.width);
        }
    }
}


bool WorldRuntime::VerifyRoute() const {
    if (!m_loaded) {
        LogError("VerifyRoute：尚未加载任何岛");
        return false;
    }
    LogInfo("── --verify-route（路线 B / B-06）──");
    bool pass = true;
    auto fail = [&](const char* what) {
        LogError("  FAIL: %s", what);
        pass = false;
    };

    const IslandDesc& d = m_desc;

    // 1) 基础点连通：spawn → dock → summit 都在岛半径内
    const float half = d.worldSize * 0.5f;
    auto insideWorld = [&](float x, float z) {
        return std::fabs(x - d.center.x) <= half + 0.01f && std::fabs(z - d.center.z) <= half + 0.01f;
    };
    if (!insideWorld(d.spawn.x, d.spawn.z)) fail("spawn 超出岛域");
    if (!insideWorld(d.dock.x, d.dock.z)) fail("dock 超出岛域");
    if (!insideWorld(d.summit.x, d.summit.z)) fail("summit 超出岛域");

    // 1b) P2 V-19 取景：出生点不得落在小船包围盒内（船固定停在 dock）。
    //     包围盒用「外接圆」判定，与船朝向无关；距离须大于 外接圆 + 玩家半径。
    {
        const float spawnDock = Dist2D(d.spawn.x, d.spawn.z, d.dock.x, d.dock.z);
        const float minClear = kBoatFootprintRadius + kPlayerRadius;
        if (spawnDock <= minClear) {
            fail(("出生点落在小船包围盒内（距码头 " + std::to_string(spawnDock) + " m ≤ " +
                  std::to_string(minClear) + " m：船体外接圆 + 玩家半径）").c_str());
        } else {
            LogInfo("  取景：出生点距码头 %.2f m > 船体包围盒 %.2f m + 玩家半径 %.2f m（出生视角不穿船）",
                    spawnDock, kBoatFootprintRadius, kPlayerRadius);
        }
    }

    // 2) 交互链可解：所有 Locked 交互物的 requiresId 必须能在列表里找到
    for (const InteractableDesc& item : d.interactables) {
        if (!item.requiresId.empty()) {
            if (m_interact.FindById(item.requiresId) < 0) {
                fail(("交互物 " + item.id + " 的前置 " + item.requiresId + " 不存在").c_str());
            }
        }
        // pos 必须在岛域内
        if (!insideWorld(item.x, item.z)) {
            fail(("交互物 " + item.id + " 超出岛域").c_str());
        }
    }

    // 3) 交互物至少 3 种（契约 ≥3）
    int kinds = 0;
    bool hasLight = false, hasBreak = false, hasPush = false;
    for (const InteractableDesc& item : d.interactables) {
        if (item.kind == InteractKind::Light) hasLight = true;
        if (item.kind == InteractKind::Break) hasBreak = true;
        if (item.kind == InteractKind::Push) hasPush = true;
    }
    kinds = (hasLight ? 1 : 0) + (hasBreak ? 1 : 0) + (hasPush ? 1 : 0);
    if (kinds < 3) fail("交互物种类 < 3（须 light/break/push 齐全）");

    // 4) 模拟一次"从 spawn 出发、走遍所有 Available 交互物"的事件链（纯内存，不碰玩家位姿）
    //    B-10 起推块是多档的，要反复触发直到没有新可交互物（一档一档推到槽位），验证事件链能收敛
    //    B-10 收尾：每档有 0.3 s 缓动、最后一档落地才 Done，所以每轮触发后把缓动快进落地
    InteractableSystem sim = m_interact;   // 拷贝一份做模拟
    PlayerPose dummy = {};
    bool anyEvent = false;
    {
        bool progressed = true;
        int rounds = 0;
        while (progressed && rounds < 64) {
            progressed = false;
            ++rounds;
            for (size_t i = 0; i < sim.Count(); ++i) {
                if (sim.State(static_cast<uint16_t>(i)) == InteractState::Available) {
                    if (sim.Trigger(static_cast<uint16_t>(i), dummy)) {
                        anyEvent = true;
                        progressed = true;
                    }
                }
            }
            // 缓动快进（一次给足，跨多少档都落地）：槽位落点由 m_pushVis = 段终点保证精确
            sim.Update(kPushEaseDuration * 64.0f);
        }
    }
    if (!anyEvent) fail("模拟交互未产生任何事件（交互链断裂）");

    // 4b) B-10：推块必须真的走进槽位（Done 后当前世界位置 = target），否则登顶前置形同虚设
    for (size_t i = 0; i < sim.Count(); ++i) {
        const uint16_t idx = static_cast<uint16_t>(i);
        const InteractableDesc& item = sim.Desc(idx);
        if (item.kind != InteractKind::Push || !item.hasTarget) continue;
        float px = 0.0f, pz = 0.0f;
        sim.PushWorldPos(idx, px, pz);
        const float miss = Dist2D(px, pz, item.targetX, item.targetZ);
        if (miss > 0.05f) {
            fail(("推块 " + item.id + " 模拟推进后未进槽位（偏差 " + std::to_string(miss) + " m）").c_str());
        }
        if (sim.State(idx) != InteractState::Done) {
            fail(("推块 " + item.id + " 进槽位后未转 Done（登顶前置不会解锁）").c_str());
        }
    }

    // 5) 存档点：至少一个 light 标记 savepoint
    bool hasSave = false;
    for (const InteractableDesc& item : d.interactables) {
        if (item.kind == InteractKind::Light && item.isSavePoint) { hasSave = true; break; }
    }
    if (!hasSave) fail("缺少 savepoint=1 的石灯");

    // 6) B-08 扩展：主路线连通性（spawn → dock → summit）——分段抽查每 10m 一点，
    //    不允许整段都泡在深水里（depth > 1.5m）或都在陡峭不可走面上。
    //    注意：spawn/dock/summit 的连通是"剧情路线"，不是"几何必走"——只要求沿途有陆地/潮间带过渡。
    auto checkRouteSegment = [&](const char* name, float ax, float az, float bx, float bz) {
        const float dx = bx - ax, dz = bz - az;
        const float len = std::sqrt(dx * dx + dz * dz);
        const int steps = std::max(2, static_cast<int>(len / 10.0f));   // 每 10m 抽一点
        int landHits = 0;
        for (int i = 0; i <= steps; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            const float x = ax + dx * t, z = az + dz * t;
            const SurfaceInfo s = QuerySurface(x, z);
            // 陆地（height>0.2）或潮间带（depth 0~1.5）都算"可通过"
            if (s.height >= 0.2f || (s.depth >= 0.0f && s.depth <= 1.5f)) {
                ++landHits;
            }
        }
        // 至少一半抽查点在陆地/潮间带
        const float ratio = static_cast<float>(landHits) / static_cast<float>(steps + 1);
        if (ratio < 0.5f) {
            fail((std::string("主路线段 ") + name + " 陆地/潮间带覆盖率 " +
                  std::to_string(ratio * 100.0f) + "% < 50%（路线断在水里）").c_str());
        }
        LogInfo("  路线段 %s：%.0f m，陆地覆盖率 %.0f%%", name, len, ratio * 100.0f);
    };
    if (m_terrain) {
        checkRouteSegment("spawn→dock", d.spawn.x, d.spawn.z, d.dock.x, d.dock.z);
        checkRouteSegment("dock→summit", d.dock.x, d.dock.z, d.summit.x, d.summit.z);
    } else {
        LogWarn("  路线连通性未校验（terrain 未绑定，--dump-world 需传地形）");
    }

    // 7) B-08 扩展：交互物必须在陆地上（不能泡水里，也不能悬在悬崖下）
    if (m_terrain) {
        for (const InteractableDesc& item : d.interactables) {
            const SurfaceInfo s = QuerySurface(item.x, item.z);
            if (s.height < 0.2f) {
                fail((std::string("交互物 ") + item.id + " 泡在水里（height=" +
                      std::to_string(s.height) + " < 0.2m）").c_str());
            }
        }
    }

    // 8) B-08 扩展：地标之间半径不重叠（避免两个图钉挤在同一点）
    for (size_t i = 0; i < d.landmarks.size(); ++i) {
        for (size_t j = i + 1; j < d.landmarks.size(); ++j) {
            const LandmarkDesc& a = d.landmarks[i];
            const LandmarkDesc& b = d.landmarks[j];
            const float dist = Dist2D(a.pos.x, a.pos.z, b.pos.x, b.pos.z);
            if (dist < (a.radius + b.radius) * 0.5f) {
                fail(("地标 " + a.id + " 与 " + b.id + " 距离 " + std::to_string(dist) + "m 过近（半径重叠）").c_str());
            }
        }
    }

    // 9) B-11：登顶判定数据可解——半径为正、必经交互物 id 全部存在
    if (!(d.summitRadius > 0.0f)) {
        fail("summit_radius 必须为正");
    }
    for (const std::string& req : d.summitRequires) {
        if (m_interact.FindById(req) < 0) {
            fail(("登顶前置 " + req + " 不是已定义的交互物").c_str());
        }
    }

    // 10) B-10：推块槽位数据可解——槽位在岛域内、不泡水、行程合理、沿途有陆地
    for (const InteractableDesc& item : d.interactables) {
        if (item.kind != InteractKind::Push || !item.hasTarget) continue;
        if (!insideWorld(item.targetX, item.targetZ)) {
            fail(("推块 " + item.id + " 的槽位超出岛域").c_str());
            continue;
        }
        const float total = Dist2D(item.x, item.z, item.targetX, item.targetZ);
        if (total < 0.5f || total > 24.0f) {
            fail(("推块 " + item.id + " 槽位行程 " + std::to_string(total) + " m 不合理（须 0.5~24 m）").c_str());
        }
        if (m_terrain) {
            const SurfaceInfo slot = QuerySurface(item.targetX, item.targetZ);
            if (slot.height < 0.2f) {
                fail(("推块 " + item.id + " 的槽位泡在水里（height=" + std::to_string(slot.height) + " < 0.2m）").c_str());
            }
            // 沿途抽 1 m 一点：石块不能被推过深水/断崖
            const int steps = std::max(2, static_cast<int>(total));
            int dryHits = 0;
            for (int i = 0; i <= steps; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(steps);
                const float x = item.x + (item.targetX - item.x) * t;
                const float z = item.z + (item.targetZ - item.z) * t;
                if (QuerySurface(x, z).height >= 0.2f) ++dryHits;
            }
            const float ratio = static_cast<float>(dryHits) / static_cast<float>(steps + 1);
            if (ratio < 1.0f) {
                fail(("推块 " + item.id + " 的推行路线只有 " + std::to_string(ratio * 100.0f) +
                      "% 在陆地（石块会推进水里）").c_str());
            }
            LogInfo("  推块槽位 %s：行程 %.1f m / 每档 %.1f m / 槽位 h=%.2f / 沿途陆地 100%%", item.id.c_str(), total,
                    item.pushStep, slot.height);
        } else {
            LogInfo("  推块槽位 %s：行程 %.1f m / 每档 %.1f m（terrain 未绑定，未校验高度）", item.id.c_str(), total,
                    item.pushStep);
        }
    }

    // 11) B-10 + B-11 联合：整条交互链模拟完成后，summit_requires 必须全部 Done（推块到位才解锁登顶）
    for (const std::string& req : d.summitRequires) {
        const int idx = sim.FindById(req);
        if (idx < 0) continue;   // 已由第 9 项报错
        if (sim.State(static_cast<uint16_t>(idx)) != InteractState::Done) {
            fail(("模拟完整交互链后登顶前置 " + req + " 仍未完成（推块未进槽位？）").c_str());
        }
    }

    // 12) B-09：收集物数据与拾取链
    //   · 第一关要求恰好 8 个；每个点在岛域/岛半径内、在陆地上且不被水淹（height >= 0.2 m）
    //   · 互不重叠（两拾取圆不相交，避免一次进圈同时触发两个点）
    //   · 整链模拟：拷贝一份运行时，按 ini 顺序从 spawn 逐点走过去（每 1 m 采样、真实 TryCollect
    //     判定半径），8 个全部拾取、事件 param 依次 1..8；已拾取点再经过不重复计数
    if (d.collectibles.size() != 8) {
        fail(("收集物 " + std::to_string(d.collectibles.size()) + " 个（第一关要求恰好 8 个）").c_str());
    }
    for (const CollectibleDesc& c : d.collectibles) {
        if (!insideWorld(c.pos.x, c.pos.z)) fail(("收集物 " + c.id + " 超出岛域").c_str());
        if (Dist2D(c.pos.x, c.pos.z, d.center.x, d.center.z) > d.radius) {
            fail(("收集物 " + c.id + " 落在岛半径外").c_str());
        }
        if (!(c.radius > 0.0f)) fail(("收集物 " + c.id + " 的拾取半径必须为正").c_str());
        if (m_terrain) {
            const SurfaceInfo s = QuerySurface(c.pos.x, c.pos.z);
            if (s.height < 0.2f) {
                fail(("收集物 " + c.id + " 泡在水里（height=" + std::to_string(s.height) + " < 0.2m）").c_str());
            } else if (!s.walkable) {
                fail(("收集物 " + c.id + " 不在可走陆地上（坡度过陡）").c_str());
            }
            LogInfo("  收集点 %s「%s」@(%.1f, %.1f) r=%.1f  h=%.2f walkable=%d", c.id.c_str(),
                    c.name.empty() ? c.id.c_str() : c.name.c_str(), c.pos.x, c.pos.z, c.radius, s.height,
                    s.walkable ? 1 : 0);
        }
    }
    for (size_t i = 0; i < d.collectibles.size(); ++i) {
        for (size_t j = i + 1; j < d.collectibles.size(); ++j) {
            const CollectibleDesc& a = d.collectibles[i];
            const CollectibleDesc& b = d.collectibles[j];
            const float dist = Dist2D(a.pos.x, a.pos.z, b.pos.x, b.pos.z);
            if (dist < a.radius + b.radius) {
                fail(("收集物 " + a.id + " 与 " + b.id + " 重叠（距离 " + std::to_string(dist) +
                      " m < 拾取半径和）").c_str());
            }
        }
    }
    {
        WorldRuntime sim = *this;   // 拷贝一份做纯内存模拟（真实拾取状态不被改动）
        std::vector<WorldEvent> simEvents;
        auto simCollect = [&](float x, float z) {
            sim.TryCollect(x, z);
            sim.DrainEvents(simEvents);
        };

        simCollect(d.spawn.x, d.spawn.z);   // 出生点若已在某点半径内，开局即拾取
        float px = d.spawn.x, pz = d.spawn.z;
        for (const CollectibleDesc& c : d.collectibles) {
            const float dx = c.pos.x - px, dz = c.pos.z - pz;
            const float len = std::sqrt(dx * dx + dz * dz);
            if (m_terrain) {
                // 直连段陆地覆盖率与主路线同口径（>= 50% 陆地/潮间带），避免收集点被水隔开
                checkRouteSegment((std::string("收集段 ") + c.id).c_str(), px, pz, c.pos.x, c.pos.z);
            }
            const int steps = std::max(1, static_cast<int>(std::ceil(len / 1.0f)));   // 每 1 m 采样
            for (int s = 1; s <= steps; ++s) {
                const float t = static_cast<float>(s) / static_cast<float>(steps);
                simCollect(px + dx * t, pz + dz * t);
            }
            px = c.pos.x;
            pz = c.pos.z;
        }

        uint32_t collectEvents = 0;
        bool paramsOk = true;
        for (const WorldEvent& e : simEvents) {
            if (e.type != EventType::Collected) continue;
            ++collectEvents;
            if (static_cast<uint32_t>(e.param + 0.5f) != collectEvents) paramsOk = false;
        }
        const uint32_t total = static_cast<uint32_t>(d.collectibles.size());
        if (collectEvents != total) {
            fail(("收集链模拟只拾取 " + std::to_string(collectEvents) + " / " + std::to_string(total) + " 个").c_str());
        }
        if (sim.CollectedCount() != total) {
            fail(("收集链模拟后计数 " + std::to_string(sim.CollectedCount()) + " ≠ " + std::to_string(total)).c_str());
        }
        if (!paramsOk) fail("收集事件 param 不是 1..8 连续递增（计数会错）");
        if (!d.collectibles.empty()) {
            const uint32_t before = sim.CollectedCount();
            sim.TryCollect(d.collectibles.front().pos.x, d.collectibles.front().pos.z);   // 再走一次已拾取点
            if (sim.CollectedCount() != before) fail("已拾取的收集点被重复计数");
        }
        LogInfo("  收集链模拟：spawn→8 点，拾取 %u / %zu 个，事件 param 1..%u %s", collectEvents,
                d.collectibles.size(), collectEvents, paramsOk ? "连续" : "跳变");
    }

    // 13) P2 V-18：走路可达性 + 岩石堵路（2 m 网格 BFS；地形未绑定时只打 WARN）
    VerifyRouteWalkability(pass);

    LogInfo("  交互物 %zu 个（light/break/push = %d/%d/%d），模拟事件链 %s",
            d.interactables.size(), hasLight, hasBreak, hasPush, anyEvent ? "通" : "断");
    LogInfo("  登顶判定：山顶 (%.1f, %.1f) r=%.1f m，必经 %zu 个%s", d.summit.x, d.summit.z, d.summitRadius,
            d.summitRequires.size(), d.summitRequires.empty() ? "（只看位置）" : "");
    LogInfo("── --verify-route 结果: %s ──", pass ? "PASS" : "FAIL");
    return pass;
}

}  // namespace si
