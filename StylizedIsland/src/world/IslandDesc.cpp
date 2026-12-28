#include "world/IslandDesc.h"

#include <algorithm>
#include <cctype>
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
        else {
            LogWarn("INI [%s] kind='%s' 非法（须 light/break/push），交互物已跳过", section.c_str(), kindStr.c_str());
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
    WarnUnknownKeys(ini, "route", {"dock", "spawn", "summit", "summit_radius", "summit_requires"});
    WarnUnknownKeys(ini, "style", {});   // [style] 的键由 B-04 StylePack 定义，CP0 先全部视为未实现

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
    LogInfo("  收集物 %zu 个（B-09）", collectibles.size());
}

}  // namespace si
