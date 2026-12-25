#include "world/IslandDesc.h"

#include <algorithm>
#include <cstring>

#include "core/Log.h"

namespace si {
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
        if (item.id.empty()) item.id = section;
        WarnUnknownKeys(ini, section.c_str(), {"id", "kind", "pos", "radius", "requires", "savepoint"});
        interactables.push_back(item);
    }

    WarnUnknownKeys(ini, "island", {"id", "name", "style", "seed", "center", "radius", "world_size"});
    WarnUnknownKeys(ini, "route", {"dock", "spawn", "summit"});
    WarnUnknownKeys(ini, "style", {});   // [style] 的键由 B-04 StylePack 定义，CP0 先全部视为未实现

    return ok;
}

void IslandDesc::LogSummary() const {
    LogInfo("岛 %u「%s」风格 %s：seed %u / 半径 %.1f m / 岛域 %.1f m / 岛心 (%.1f, %.1f)", id, name.c_str(),
            style.c_str(), seed, radius, worldSize, center.x, center.z);
    LogInfo("  码头 (%.1f, %.1f)  出生点 (%.1f, %.1f)  山顶 (%.1f, %.1f)  地标 %zu 个", dock.x, dock.z, spawn.x,
            spawn.z, summit.x, summit.z, landmarks.size());
    for (const LandmarkDesc& lm : landmarks) {
        LogInfo("  地标 %s [%s] (%.1f, %.1f) r=%.1f", lm.id.c_str(), lm.kind.c_str(), lm.pos.x, lm.pos.z,
                lm.radius);
    }
}

}  // namespace si
