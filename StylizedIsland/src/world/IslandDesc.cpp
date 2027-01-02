#include "world/IslandDesc.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

#include "core/Log.h"

namespace si {

// B-13：kind 字符串 → LandmarkPin.kind（0~7 对齐 C 的 kLandmarkTags；未知 → kLandmarkKindUnknown）
uint8_t LandmarkKindToPinKind(const std::string& kind) {
    std::string k;
    k.reserve(kind.size());
    for (char c : kind) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            k.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    if (k == "summit" || k == "peak" || k == "mountain") return 0;   // 山顶
    // 码头：船位/栈桥/港与码头同属「水域停靠点」，C 侧只有「码头」一个标签
    if (k == "dock" || k == "pier" || k == "harbor" || k == "harbour" || k == "boat") return 1;
    if (k == "lantern" || k == "light" || k == "lamp") return 2;     // 石灯
    if (k == "bridge") return 3;                                     // 木桥
    if (k == "well" || k == "spring" || k == "water") return 4;      // 泉水
    if (k == "lookout" || k == "lighthouse" || k == "tower") return 5;   // 瞭望台
    if (k == "cave") return 6;                                       // 洞穴
    if (k == "shrine" || k == "torii" || k == "temple") return 7;    // 神社
    return kLandmarkKindUnknown;
}

namespace {

bool IsKnownKey(const std::vector<std::string>& known, const std::string& key) {
    return std::find(known.begin(), known.end(), key) != known.end();
}

// 未知键只 WARN 不崩（规格要求），方便组员手改 ini 时发现拼写错误
void WarnUnknownKeys(const IniDoc& ini, const char* section, const std::vector<std::string>& known) {
    for (const std::string& key : ini.Keys(section)) {
        if (!IsKnownKey(known, key)) {
            LogWarn("INI [%s] 未知键 '%s'（第 %d 行）已忽略", section, key.c_str(), ini.LineOf(section, key.c_str()));
        }
    }
}

bool StartsWith(const std::string& s, const char* prefix) {
    const size_t n = std::strlen(prefix);
    return s.size() >= n && s.compare(0, n, prefix) == 0;
}

// B-11：逗号分隔的 id 列表（"a, b,c" → {"a","b","c"}；空串 → 空列表），去首尾空白
std::vector<std::string> SplitIds(const std::string& text) {
    std::vector<std::string> out;
    size_t begin = 0;
    while (begin <= text.size()) {
        size_t end = text.find(',', begin);
        if (end == std::string::npos) end = text.size();
        const std::string token = text.substr(begin, end - begin);
        const size_t first = token.find_first_not_of(" \t\r\n");
        const size_t last = token.find_last_not_of(" \t\r\n");
        if (first != std::string::npos) out.push_back(token.substr(first, last - first + 1));
        begin = end + 1;
    }
    return out;
}

// 批次2：解析 "x1,z1|x2,z2|..." 折线（分隔符 | / ; 两者兼容，容忍空格；非法片段 WARN 并跳过）
//   注意：本 ini 方言里 ';' 是行内注释符，值里只能用 '|'——';' 兼容仅留给容错。
std::vector<IslandPoint> ParsePath(const std::string& text, const char* section) {
    std::vector<IslandPoint> out;
    size_t begin = 0;
    while (begin <= text.size()) {
        size_t end = text.find('|', begin);
        const size_t semi = text.find(';', begin);
        if (semi != std::string::npos && (end == std::string::npos || semi < end)) end = semi;
        const std::string token = text.substr(begin, (end == std::string::npos) ? text.size() - begin
                                                                               : end - begin);
        float x = 0.0f, z = 0.0f;
        bool got = false;
        const size_t comma = token.find(',');
        if (comma != std::string::npos) {
            const char* px = token.c_str();
            char* endX = nullptr;
            x = std::strtof(px, &endX);
            if (endX != px) {
                const char* pz = token.c_str() + comma + 1;
                char* endZ = nullptr;
                z = std::strtof(pz, &endZ);
                got = (endZ != pz);
            }
        }
        if (got) {
            out.push_back({x, z});
        } else if (token.find_first_not_of(" \t\r\n") != std::string::npos) {
            LogWarn("INI [%s] path 片段 '%s' 非法（应为 'x, z'），已跳过", section, token.c_str());
        }
        if (end == std::string::npos) break;
        begin = end + 1;
    }
    return out;
}

}  // namespace

bool IslandDesc::LoadFromIni(const IniDoc& ini) {
    bool ok = true;

    uint32_t idValue = 0;
    if (ini.GetUInt("island", "id", idValue)) {
        id = idValue;
    } else {
        LogError("INI [island] 缺少必需的 id");
        ok = false;
    }

    uint32_t seedValue = 0;
    if (ini.GetUInt("island", "seed", seedValue)) {
        seed = seedValue;
    } else {
        LogError("INI [island] 缺少必需的 seed（世界生成必须用固定种子）");
        ok = false;
    }

    float radiusValue = 0.0f;
    if (ini.GetFloat("island", "radius", radiusValue)) {
        radius = radiusValue;
    } else {
        LogError("INI [island] 缺少必需的 radius");
        ok = false;
    }

    float sizeValue = 0.0f;
    if (ini.GetFloat("island", "world_size", sizeValue)) {
        worldSize = sizeValue;
    } else {
        LogError("INI [island] 缺少必需的 world_size");
        ok = false;
    }

    // 缺省值沿用结构体默认（先用局部副本取 c_str，避免自赋值悬垂）
    const std::string nameFallback = name;
    const std::string styleFallback = style;
    name = ini.GetString("island", "name", nameFallback.c_str());
    style = ini.GetString("island", "style", styleFallback.c_str());

    // center / dock / spawn / summit 用 "x, z"；缺省时沿用结构体默认值（岛心 / 原点）
    ini.GetFloat2("island", "center", center.x, center.z);

    // [route] 属 B-05 的数据；CP0 先读点，未填则等于岛心（后续由 B-05 校准）
    dock = center;
    spawn = center;
    summit = center;
    if (ini.Has("route", "dock")) ini.GetFloat2("route", "dock", dock.x, dock.z);
    if (ini.Has("route", "spawn")) ini.GetFloat2("route", "spawn", spawn.x, spawn.z);
    if (ini.Has("route", "summit")) ini.GetFloat2("route", "summit", summit.x, summit.z);

    // B-11：登顶判定数据——半径（缺省沿用结构体默认）+ 必经交互物 id（逗号分隔，空 = 只看位置）
    ini.GetFloat("route", "summit_radius", summitRadius);
    summitRequires = SplitIds(ini.GetString("route", "summit_requires", ""));
    // 环岛门链：GameFlow 按 flow 顺序逐个把交互物作为目标点推进（空 = 旧行为按 kind 分批）
    flowOrder = SplitIds(ini.GetString("route", "flow", ""));
    if (summitRadius <= 0.0f) {
        LogError("INI [route] summit_radius 必须为正（当前 %.1f）", summitRadius);
        ok = false;
    }

    if (radius <= 0.0f || worldSize <= 0.0f) {
        LogError("INI [island] radius / world_size 必须为正（当前 %.1f / %.1f）", radius, worldSize);
        ok = false;
    } else if (radius * 2.0f > worldSize + 0.5f) {
        LogWarn("INI [island] radius * 2（%.1f）超过 world_size（%.1f），陆地会顶到岛域边界", radius * 2.0f, worldSize);
    }

    // ── 地标：[landmark.01] … [landmark.NN] ──
    landmarks.clear();
    for (const std::string& section : ini.Sections()) {
        if (!StartsWith(section, "landmark.")) continue;

        LandmarkDesc lm;
        lm.id = ini.GetString(section.c_str(), "id", "");
        lm.kind = ini.GetString(section.c_str(), "kind", "unknown");
        if (!ini.GetFloat2(section.c_str(), "pos", lm.pos.x, lm.pos.z)) {
            LogWarn("INI [%s] 缺少合法的 pos，地标已跳过", section.c_str());
            continue;
        }
        ini.GetFloat(section.c_str(), "radius", lm.radius);
        if (lm.id.empty()) {
            lm.id = section;   // 没写 id 就用节名，保证日志可定位
        }
        WarnUnknownKeys(ini, section.c_str(), {"id", "kind", "pos", "radius"});
        landmarks.push_back(lm);
    }

    // ── 交互物：[interact.01] … [interact.NN]（B-06）──
    interactables.clear();
    for (const std::string& section : ini.Sections()) {
        if (!StartsWith(section, "interact.")) continue;

        InteractableDesc item;
        item.id = ini.GetString(section.c_str(), "id", "");
        const std::string kindStr = ini.GetString(section.c_str(), "kind", "");
        if (kindStr == "light") item.kind = InteractKind::Light;
        else if (kindStr == "break") item.kind = InteractKind::Break;
        else if (kindStr == "push") item.kind = InteractKind::Push;
        else if (kindStr == "altar") item.kind = InteractKind::Altar;   // 批次33：山顶神祠祈愿装置
        else {
            LogWarn("INI [%s] kind='%s' 非法（须 light/break/push/altar），交互物已跳过", section.c_str(), kindStr.c_str());
            continue;
        }
        if (!ini.GetFloat2(section.c_str(), "pos", item.x, item.z)) {
            LogWarn("INI [%s] 缺少合法的 pos，交互物已跳过", section.c_str());
            continue;
        }
        ini.GetFloat(section.c_str(), "radius", item.interactRadius);
        item.requiresId = ini.GetString(section.c_str(), "requires", "");
        uint32_t saveVal = 0;
        if (ini.GetUInt(section.c_str(), "savepoint", saveVal)) item.isSavePoint = (saveVal != 0);

        // B-10：推块槽位 target = "x, z"（仅 push 有效）与每档推进距离 step（米，缺省 1.6）
        if (ini.Has(section.c_str(), "target")) {
            if (item.kind != InteractKind::Push) {
                LogWarn("INI [%s] target 只对 kind=push 有效，已忽略", section.c_str());
            } else if (!ini.GetFloat2(section.c_str(), "target", item.targetX, item.targetZ)) {
                LogWarn("INI [%s] target 格式非法（应为 'x, z'），已忽略槽位", section.c_str());
            } else {
                const float tdx = item.targetX - item.x;
                const float tdz = item.targetZ - item.z;
                if (tdx * tdx + tdz * tdz < 0.25f) {
                    LogWarn("INI [%s] target 与 pos 相距 < 0.5 m（石块没有可推行程），已忽略槽位", section.c_str());
                } else {
                    item.hasTarget = true;
                }
            }
        }
        if (ini.Has(section.c_str(), "step")) {
            float step = 0.0f;
            if (ini.GetFloat(section.c_str(), "step", step) && step > 0.0f) {
                item.pushStep = step;
            } else {
                LogWarn("INI [%s] step 必须为正（当前非法），沿用缺省 %.1f m", section.c_str(), item.pushStep);
            }
        }

        if (item.id.empty()) item.id = section;
        WarnUnknownKeys(ini, section.c_str(), {"id", "kind", "pos", "radius", "requires", "savepoint", "target", "step"});
        interactables.push_back(item);
    }

    // ── B-09：收集物 [collect.01] … [collect.NN] ──
    collectibles.clear();
    for (const std::string& section : ini.Sections()) {
        if (!StartsWith(section, "collect.")) continue;

        CollectibleDesc item;
        item.id = ini.GetString(section.c_str(), "id", "");
        item.name = ini.GetString(section.c_str(), "name", "");
        if (!ini.GetFloat2(section.c_str(), "pos", item.pos.x, item.pos.z)) {
            LogWarn("INI [%s] 缺少合法的 pos，收集物已跳过", section.c_str());
            continue;
        }
        if (ini.Has(section.c_str(), "radius")) {
            float r = item.radius;
            if (ini.GetFloat(section.c_str(), "radius", r) && r > 0.0f) {
                item.radius = r;
            } else {
                LogWarn("INI [%s] radius 必须为正（当前非法），沿用缺省 %.1f m", section.c_str(), item.radius);
            }
        }
        if (item.id.empty()) item.id = section;   // 没写 id 就用节名，保证日志可定位
        WarnUnknownKeys(ini, section.c_str(), {"id", "name", "pos", "radius"});
        collectibles.push_back(item);
    }

    WarnUnknownKeys(ini, "island", {"id", "name", "style", "seed", "center", "radius", "world_size"});
    WarnUnknownKeys(ini, "route", {"dock", "spawn", "summit", "summit_radius", "summit_requires", "flow"});
    WarnUnknownKeys(ini, "style", {});   // [style] 的键由 B-04 StylePack 定义，CP0 先全部视为未实现

    // ── 批次2：跳跃平台 [jump.01] … [jump.NN]（断桥桥面 / 跳台石台）──
    jumpPads.clear();
    for (const std::string& section : ini.Sections()) {
        if (!StartsWith(section, "jump.")) continue;

        JumpPadDesc pad;
        pad.id = ini.GetString(section.c_str(), "id", "");
        pad.kind = ini.GetString(section.c_str(), "kind", "step");
        if (!ini.GetFloat2(section.c_str(), "pos", pad.pos.x, pad.pos.z)) {
            LogWarn("INI [%s] 缺少合法的 pos，跳跃平台已跳过", section.c_str());
            continue;
        }
        ini.GetFloat(section.c_str(), "rise", pad.rise);
        if (ini.Has(section.c_str(), "size")) {
            float hx = pad.halfX, hz = pad.halfZ;
            if (ini.GetFloat2(section.c_str(), "size", hx, hz) && hx > 0.0f && hz > 0.0f) {
                pad.halfX = hx;
                pad.halfZ = hz;
            } else {
                LogWarn("INI [%s] size 非法（应为正的 'halfX, halfZ'），沿用缺省 %.1f, %.1f", section.c_str(),
                        pad.halfX, pad.halfZ);
            }
        }
        ini.GetFloat(section.c_str(), "yaw", pad.yaw);
        if (pad.rise < 0.0f || pad.rise > 3.0f) {
            LogWarn("INI [%s] rise=%.2f 超出合理范围 [0, 3]（跳高上限 1.2 m），沿用 0.9", section.c_str(), pad.rise);
            pad.rise = 0.9f;
        }
        if (pad.id.empty()) pad.id = section;
        WarnUnknownKeys(ini, section.c_str(), {"id", "kind", "pos", "rise", "size", "yaw"});
        jumpPads.push_back(pad);
    }

    // ── 批次2：参道灯笼线 [guide]（path 折线 + 间距；缺节 = 不摆装饰灯笼）──
    guide = GuideDesc{};
    if (ini.Has("guide", "path")) {
        guide.path = ParsePath(ini.GetString("guide", "path", ""), "guide");
        if (guide.path.size() < 2) {
            LogWarn("INI [guide] path 少于 2 个合法顶点，参道灯笼线不生效");
            guide.path.clear();
        }
    }
    if (ini.Has("guide", "spacing")) {
        float v = guide.spacing;
        if (ini.GetFloat("guide", "spacing", v) && v >= 3.0f && v <= 60.0f) {
            guide.spacing = v;
        } else {
            LogWarn("INI [guide] spacing 非法（应在 [3, 60]），沿用 %.1f", guide.spacing);
        }
    }
    if (ini.Has("guide", "jump_spacing")) {
        float v = guide.jumpSpacing;
        if (ini.GetFloat("guide", "jump_spacing", v) && v >= 3.0f && v <= 60.0f) {
            guide.jumpSpacing = v;
        } else {
            LogWarn("INI [guide] jump_spacing 非法（应在 [3, 60]），沿用 %.1f", guide.jumpSpacing);
        }
    }
    WarnUnknownKeys(ini, "guide", {"path", "spacing", "jump_spacing"});

    // ── 批次7：奖励支线 [side.01] … [side.NN]（path 折线）──
    sideTrails.clear();
    for (const std::string& section : ini.Sections()) {
        if (!StartsWith(section, "side.")) continue;
        SideTrailDesc st;
        st.id = ini.GetString(section.c_str(), "id", "");
        if (st.id.empty()) st.id = section;
        st.path = ParsePath(ini.GetString(section.c_str(), "path", ""), section.c_str());
        WarnUnknownKeys(ini, section.c_str(), {"id", "path"});
        if (st.path.size() < 2) {
            LogWarn("INI [%s] path 少于 2 个合法顶点，支线已跳过", section.c_str());
            continue;
        }
        sideTrails.push_back(st);
    }

    // ── 批次7：断崖地裂 [gully.01] … [gully.NN]（a/b 端点 + 半宽/陡壁过渡/深度/两端缓坡）──
    gullies.clear();
    for (const std::string& section : ini.Sections()) {
        if (!StartsWith(section, "gully.")) continue;
        GullyDesc g;
        g.id = ini.GetString(section.c_str(), "id", "");
        if (g.id.empty()) g.id = section;
        if (!ini.GetFloat2(section.c_str(), "a", g.a.x, g.a.z) ||
            !ini.GetFloat2(section.c_str(), "b", g.b.x, g.b.z)) {
            LogWarn("INI [%s] 缺少合法的 a / b 端点，地裂已跳过", section.c_str());
            continue;
        }
        ini.GetFloat(section.c_str(), "half_width", g.halfWidth);
        ini.GetFloat(section.c_str(), "blend", g.blend);
        ini.GetFloat(section.c_str(), "depth", g.depth);
        ini.GetFloat(section.c_str(), "taper_a", g.taperA);
        ini.GetFloat(section.c_str(), "taper_b", g.taperB);
        WarnUnknownKeys(ini, section.c_str(), {"id", "a", "b", "half_width", "blend", "depth", "taper_a", "taper_b"});
        const float dx = g.b.x - g.a.x, dz = g.b.z - g.a.z;
        if (dx * dx + dz * dz < 1.0f || g.halfWidth <= 0.0f || g.blend <= 0.0f || g.depth <= 0.0f) {
            LogWarn("INI [%s] 地裂参数非法（长度/半宽/过渡/深度必须为正），已跳过", section.c_str());
            continue;
        }
        gullies.push_back(g);
    }

    // ── 批次8：推块机关门 [barrier.01] … [barrier.NN]（a/b 横跨路面两端点 + 门高 + unlock_by 交互物）──
    barriers.clear();
    for (const std::string& section : ini.Sections()) {
        if (!StartsWith(section, "barrier.")) continue;
        BarrierDesc bd;
        bd.id = ini.GetString(section.c_str(), "id", "");
        if (bd.id.empty()) bd.id = section;
        if (!ini.GetFloat2(section.c_str(), "a", bd.a.x, bd.a.z) ||
            !ini.GetFloat2(section.c_str(), "b", bd.b.x, bd.b.z)) {
            LogWarn("INI [%s] 缺少合法的 a / b 端点，机关门已跳过", section.c_str());
            continue;
        }
        ini.GetFloat(section.c_str(), "height", bd.height);
        bd.unlockBy = ini.GetString(section.c_str(), "unlock_by", "");
        float sbFlag = 0.0f;
        ini.GetFloat(section.c_str(), "side_block", sbFlag);
        bd.sideBlock = sbFlag > 0.5f;
        WarnUnknownKeys(ini, section.c_str(), {"id", "a", "b", "height", "unlock_by", "side_block"});
        const float dx = bd.b.x - bd.a.x, dz = bd.b.z - bd.a.z;
        if (dx * dx + dz * dz < 4.0f || bd.height < 1.0f || bd.height > 6.0f) {
            LogWarn("INI [%s] 机关门参数非法（门宽须 ≥2 m、门高 1~6 m），已跳过", section.c_str());
            continue;
        }
        if (bd.unlockBy.empty()) {
            LogWarn("INI [%s] 机关门缺少 unlock_by（没有解锁条件），已跳过", section.c_str());
            continue;
        }
        barriers.push_back(bd);
    }

    // ── 批次30：四岬观景凉亭 [pavilion.01]… ──
    pavilions.clear();
    for (const std::string& section : ini.Sections()) {
        if (!StartsWith(section, "pavilion.")) continue;
        PavilionDesc pv;
        pv.id = ini.GetString(section.c_str(), "id", "");
        if (pv.id.empty()) pv.id = section;
        if (!ini.GetFloat2(section.c_str(), "pos", pv.pos.x, pv.pos.z)) {
            LogWarn("INI [%s] 缺少 pos，凉亭已跳过", section.c_str());
            continue;
        }
        ini.GetFloat(section.c_str(), "yaw", pv.yaw);
        ini.GetFloat(section.c_str(), "rise", pv.rise);
        ini.GetFloat(section.c_str(), "half_w", pv.halfW);
        ini.GetFloat(section.c_str(), "half_d", pv.halfD);
        ini.GetFloat(section.c_str(), "stair_half_w", pv.stairHalfW);
        ini.GetFloat(section.c_str(), "stair_len", pv.stairLen);
        WarnUnknownKeys(ini, section.c_str(), {"id", "pos", "yaw", "rise", "half_w", "half_d", "stair_half_w", "stair_len"});
        if (pv.halfW < 2.0f || pv.halfD < 2.0f || pv.rise < 1.0f || pv.stairLen < 1.0f) {
            LogWarn("INI [%s] 凉亭尺寸非法，已跳过", section.c_str());
            continue;
        }
        pavilions.push_back(pv);
    }

    // ── 批次32：蓝色史莱姆 [slime.01] … [slime.NN]（支线环岛巡礼上的可选敌人）──
    slimes.clear();
    for (const std::string& section : ini.Sections()) {
        if (!StartsWith(section, "slime.")) continue;
        SlimeDesc sd;
        sd.id = ini.GetString(section.c_str(), "id", "");
        if (sd.id.empty()) sd.id = section;
        if (!ini.GetFloat2(section.c_str(), "pos", sd.pos.x, sd.pos.z)) {
            LogWarn("INI [%s] 缺少合法的 pos，史莱姆已跳过", section.c_str());
            continue;
        }
        if (ini.Has(section.c_str(), "hp")) {
            float hpVal = static_cast<float>(sd.hp);
            if (ini.GetFloat(section.c_str(), "hp", hpVal) && hpVal >= 1.0f && hpVal <= 10.0f) {
                sd.hp = static_cast<int>(hpVal + 0.5f);
            } else {
                LogWarn("INI [%s] hp 非法（应为 1~10），沿用 %d", section.c_str(), sd.hp);
            }
        }
        WarnUnknownKeys(ini, section.c_str(), {"id", "pos", "hp"});
        slimes.push_back(sd);
    }

    return ok;
}

void IslandDesc::LogSummary() const {
    LogInfo("岛 %u「%s」风格 %s：seed %u / 半径 %.1f m / 岛域 %.1f m / 岛心 (%.1f, %.1f)", id, name.c_str(),
            style.c_str(), seed, radius, worldSize, center.x, center.z);
    LogInfo("  码头 (%.1f, %.1f)  出生点 (%.1f, %.1f)  山顶 (%.1f, %.1f) r=%.1f m  地标 %zu 个", dock.x, dock.z,
            spawn.x, spawn.z, summit.x, summit.z, summitRadius, landmarks.size());
    if (!summitRequires.empty()) {
        std::string ids;
        for (const std::string& id : summitRequires) {
            if (!ids.empty()) ids += ", ";
            ids += id;
        }
        LogInfo("  登顶前置 %zu 个: %s", summitRequires.size(), ids.c_str());
    }
    for (const LandmarkDesc& lm : landmarks) {
        LogInfo("  地标 %s [%s] (%.1f, %.1f) r=%.1f  pinKind=%u", lm.id.c_str(), lm.kind.c_str(), lm.pos.x, lm.pos.z,
                lm.radius, static_cast<unsigned>(LandmarkKindToPinKind(lm.kind)));
    }
    LogInfo("  收集物 %zu 个（B-09）；奖励支线 %zu 条；断崖地裂 %zu 条；机关门 %zu 道；凉亭 %zu 座；史莱姆 %zu 只",
            collectibles.size(), sideTrails.size(), gullies.size(), barriers.size(), pavilions.size(),
            slimes.size());
}

}  // namespace si
