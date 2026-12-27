#include "world/WorldRuntime.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "core/Log.h"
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

// 仅用于日志输出：非 ASCII 字符按 '?' 显示（不影响实际文件读写）
std::string NarrowForLog(const std::wstring& w) {
    std::string out;
    out.reserve(w.size());
    for (wchar_t c : w) out.push_back((c > 0 && c < 128) ? static_cast<char>(c) : '?');
    return out;
}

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
    for (const InteractableDesc& item : m_desc.interactables) {
        m_interact.Add(item);
    }
    LogInfo("B-06 交互系统已初始化：%zu 个交互物", m_interact.Count());

    LogInfo("BuildIslandCpu（CP0 首岛等价 no-op）：数据校验 %s%s", ok ? "通过" : "失败",
            terrain ? "；海图已烘焙" : "（未传入地形，跳过海图烘焙）");
    return ok;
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
        LogInfo("  地标 %u 个已写入图钉表（kind=0 占位）", map->landmarkCount);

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

    LogInfo("── --dump-world 结果: %s（地标 %zu 个）──", pass ? "PASS" : "FAIL", d.landmarks.size());
}

// ── P1 V-10：探索迷雾 + 地标发现 ──
uint32_t WorldRuntime::RevealFog(float wx, float wz, float radius) {
    if (!m_mapBaked) return 0;
    const uint32_t newly = m_mapBaker.RevealFog(wx, wz, radius, 0.0f, m_desc.center.x, m_desc.center.z);
    m_mapBaker.MarkLandmarksDiscovered(wx, wz, radius);
    return newly;
}

// ── P1 V-08/V-11：交互物当前世界位置（Push 石块推走后沿「岛心方向」移一档；其余不变）──
void WorldRuntime::InteractableWorldPos(uint16_t idx, float& outX, float& outZ) const {
    outX = 0.0f;
    outZ = 0.0f;
    if (idx >= m_interact.Count()) return;
    const InteractableDesc& d = m_interact.Desc(idx);
    outX = d.x;
    outZ = d.z;
    if (d.kind == InteractKind::Push && m_interact.State(idx) == InteractState::Done) {
        const float dx = m_desc.center.x - d.x;
        const float dz = m_desc.center.z - d.z;
        const float len = std::sqrt(dx * dx + dz * dz);
        if (len > 1e-3f) {
            outX += dx / len * kBlockPushDist;
            outZ += dz / len * kBlockPushDist;
        }
    }
}

bool WorldRuntime::CollidesInteractable(float x, float z, float radius) const {
    for (size_t i = 0; i < m_interact.Count(); ++i) {
        const uint16_t idx = static_cast<uint16_t>(i);
        const InteractableDesc& d = m_interact.Desc(idx);
        const InteractState st = m_interact.State(idx);
        float ox = d.x, oz = d.z;
        float r = 0.55f;
        if (d.kind == InteractKind::Break) {
            if (st == InteractState::Done) continue;   // 已击碎：不再挡路
            r = 0.95f;
        } else if (d.kind == InteractKind::Push) {
            InteractableWorldPos(idx, ox, oz);
            r = 0.70f;
        } else if (d.kind == InteractKind::Light) {
            r = 0.55f;
        } else {
            continue;
        }
        const float dx = x - ox, dz = z - oz;
        const float rr = r + radius;
        if (dx * dx + dz * dz < rr * rr) return true;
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
    //    对每个无前置的交互物 Trigger 一次，验证事件队列能产生 InteractableChanged
    InteractableSystem sim = m_interact;   // 拷贝一份做模拟
    PlayerPose dummy = {};
    bool anyEvent = false;
    for (size_t i = 0; i < sim.Count(); ++i) {
        if (sim.State(static_cast<uint16_t>(i)) == InteractState::Available) {
            if (sim.Trigger(static_cast<uint16_t>(i), dummy)) {
                anyEvent = true;
            }
        }
    }
    if (!anyEvent) fail("模拟交互未产生任何事件（交互链断裂）");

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

    LogInfo("  交互物 %zu 个（light/break/push = %d/%d/%d），模拟事件链 %s",
            d.interactables.size(), hasLight, hasBreak, hasPush, anyEvent ? "通" : "断");
    LogInfo("── --verify-route 结果: %s ──", pass ? "PASS" : "FAIL");
    return pass;
}

}  // namespace si
