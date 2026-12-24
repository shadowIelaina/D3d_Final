#include "ui/TuningPanel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

#include "core/Log.h"

namespace si {
namespace {

// 直接写 VK 码（不引入 windows.h；与 Camera.cpp 同一做法）
constexpr int kVkTab = 0x09;
constexpr int kVkLeft = 0x25;
constexpr int kVkUp = 0x26;
constexpr int kVkRight = 0x27;
constexpr int kVkDown = 0x28;
constexpr int kVkF5 = 0x74;
constexpr int kVkF6 = 0x75;
constexpr int kVkF7 = 0x76;

enum ItemFlags : uint8_t {
    kDeg = 1,       // 角度后缀 DEG（显示用）
    kMeters = 2,    // 米后缀 M（显示用）
    kWrap360 = 4,   // 0..360 环绕
    kDiscrete = 8,  // 离散枚举（用 int TuningParams::* i）
};

struct Item {
    const char* label;
    float TuningParams::* f;
    int TuningParams::* i;
    float step;
    float lo;
    float hi;
    int decimals;
    uint8_t flags;
};

Item Float(const char* label, float TuningParams::* f, float step, float lo, float hi, int decimals,
           uint8_t flags = 0) {
    return Item{label, f, nullptr, step, lo, hi, decimals, flags};
}
Item Discrete(const char* label, int TuningParams::* i, int count) {
    return Item{label, nullptr, i, 1.0f, 0.0f, static_cast<float>(count - 1), 0, kDiscrete};
}

const char* const kPaletteNames[] = {"CLEAR", "VIVID", "PASTEL", "GOLDEN", "TWILIGHT"};
constexpr int kPaletteCount = 5;

// ── 页 / 项定义（顺序即面板显示顺序） ──
const Item kItemsTimeSky[] = {
    Discrete("PALETTE", &TuningParams::palette, kPaletteCount),
    Float("SUN AZIMUTH", &TuningParams::sunAzimuth, 2.0f, 0.0f, 358.0f, 0, kDeg | kWrap360),
    Float("SUN ELEVATION", &TuningParams::sunElevation, 1.0f, 6.0f, 74.0f, 0, kDeg),
    Float("SUN GAIN", &TuningParams::sunGain, 0.05f, 0.40f, 2.00f, 2),
    Float("AMBIENT", &TuningParams::ambient, 0.05f, 0.40f, 2.00f, 2),
    Float("SKY SAT", &TuningParams::skySat, 0.05f, 0.50f, 1.60f, 2),
};
const Item kItemsCel[] = {
    Float("CEL STEPS", &TuningParams::celSteps, 1.0f, 2.0f, 5.0f, 0),
    Float("CEL SOFTNESS", &TuningParams::celSoftness, 0.05f, 0.40f, 2.00f, 2),
    Float("CEL FLOOR", &TuningParams::celFloor, 0.01f, 0.12f, 0.50f, 2),
};
const Item kItemsAtmos[] = {
    Float("FOG START", &TuningParams::fogStart, 10.0f, 60.0f, 700.0f, 0, kMeters),
    Float("FOG END", &TuningParams::fogEnd, 20.0f, 500.0f, 2600.0f, 0, kMeters),
    Float("FOG DENSITY", &TuningParams::fogDensity, 0.05f, 0.00f, 2.00f, 2),
    Float("WIND STRENGTH", &TuningParams::windStrength, 0.05f, 0.00f, 1.50f, 2),
    Float("WIND FREQ", &TuningParams::windFreq, 0.05f, 0.00f, 1.50f, 2),
};
const Item kItemsPost[] = {
    Float("BLOOM", &TuningParams::bloom, 0.02f, 0.00f, 1.20f, 2),
    Float("EXPOSURE", &TuningParams::exposure, 0.02f, 0.40f, 1.80f, 2),
    Float("SSAO", &TuningParams::ssao, 0.05f, 0.00f, 1.50f, 2),
    Float("SSAO RADIUS", &TuningParams::ssaoRadius, 0.05f, 0.30f, 2.50f, 2),
    Float("OUTLINE", &TuningParams::outline, 0.05f, 0.00f, 1.50f, 2),
    Float("TAA WEIGHT", &TuningParams::taaWeight, 0.01f, 0.50f, 0.97f, 2),
};
const Item kItemsWater[] = {
    Float("FOAM CELL SIZE", &TuningParams::latticeCell, 0.05f, 0.50f, 2.00f, 2),
    Float("FOAM COVERAGE", &TuningParams::foamCoverage, 0.02f, -0.40f, 0.40f, 2),
    Float("SWELL GAIN", &TuningParams::swellGain, 0.05f, 0.00f, 2.00f, 2),
    Float("WHITECAP BIAS", &TuningParams::whitecapBias, 0.05f, -0.50f, 0.50f, 2),
    Float("SHORE RING SPEED", &TuningParams::shoreRingSpeed, 0.10f, 0.00f, 3.00f, 1),
    Float("BOAT RING RADIUS", &TuningParams::boatRingRadius, 0.05f, 0.50f, 2.00f, 2),
    Float("BOAT RING GAIN", &TuningParams::boatRingGain, 0.05f, 0.00f, 1.50f, 2),
};

struct Page {
    const char* name;
    const Item* items;
    int count;
};

constexpr int kCelPage = 1;
const Page kPages[] = {
    {"TIME + SKY", kItemsTimeSky, static_cast<int>(sizeof(kItemsTimeSky) / sizeof(Item))},
    {"CEL SHADING", kItemsCel, static_cast<int>(sizeof(kItemsCel) / sizeof(Item))},
    {"ATMOSPHERE", kItemsAtmos, static_cast<int>(sizeof(kItemsAtmos) / sizeof(Item))},
    {"POST FX", kItemsPost, static_cast<int>(sizeof(kItemsPost) / sizeof(Item))},
    {"WATER", kItemsWater, static_cast<int>(sizeof(kItemsWater) / sizeof(Item))},
};
constexpr int kPageCount = static_cast<int>(sizeof(kPages) / sizeof(Page));

void FormatValue(const Item& it, const TuningParams& p, char* out, size_t n) {
    if (it.flags & kDiscrete) {
        int idx = p.*(it.i);
        if (idx < 0) idx = 0;
        if (idx >= kPaletteCount) idx = kPaletteCount - 1;
        std::snprintf(out, n, "%s", kPaletteNames[idx]);
        return;
    }
    const float v = p.*(it.f);
    const char* suffix = (it.flags & kDeg) ? " DEG" : ((it.flags & kMeters) ? " M" : "");
    std::snprintf(out, n, "%.*f%s", it.decimals, v, suffix);
}

}  // namespace

TuningPanel::TuningPanel() {
    m_params = Defaults();
    Sanitize();
}

const TuningParams& TuningPanel::Defaults() {
    static const TuningParams d;
    return d;
}

void TuningPanel::Sanitize() {
    // 逐项夹到合法区间（读文件 / 调值后都走一遍）
    for (int pi = 0; pi < kPageCount; ++pi) {
        const Page& pg = kPages[pi];
        for (int r = 0; r < pg.count; ++r) {
            const Item& it = pg.items[r];
            if (it.flags & kDiscrete) {
                int& v = m_params.*(it.i);
                v = std::clamp(v, static_cast<int>(it.lo), static_cast<int>(it.hi));
            } else {
                float& v = m_params.*(it.f);
                v = std::clamp(v, it.lo, it.hi);
            }
        }
    }
    // 雾区间必须留出至少 100 m，否则着色器的 (end - start) 退化
    if (m_params.fogEnd < m_params.fogStart + 100.0f) m_params.fogEnd = m_params.fogStart + 100.0f;
    if (m_params.fogEnd > 2600.0f) m_params.fogEnd = 2600.0f;
    if (m_params.fogStart > m_params.fogEnd - 100.0f) m_params.fogStart = m_params.fogEnd - 100.0f;
}

void TuningPanel::ResetAll() {
    m_params = Defaults();
    Sanitize();
}

void TuningPanel::ApplyTimePreset(int which) {
    TuningParams& p = m_params;
    if (which == 0) {          // MORNING：斜射暖白晨光 + 淡彩天空 + 轻微晨雾
        p.sunAzimuth = 95.0f;
        p.sunElevation = 30.0f;
        p.palette = 2;         // PASTEL
        p.skySat = 1.0f;
        p.sunGain = 1.0f;
        p.ambient = 1.10f;
        p.fogDensity = 1.00f;
        p.exposure = 0.95f;
    } else if (which == 1) {   // NOON：高角度白亮日光 + 通透蓝天
        p.sunAzimuth = 41.0f;
        p.sunElevation = 72.0f;
        p.palette = 0;         // CLEAR
        p.skySat = 1.05f;
        p.sunGain = 1.0f;
        p.ambient = 1.00f;
        p.fogDensity = 0.85f;
        p.exposure = 0.90f;
    } else {                   // DUSK：低角度金色夕照 + GOLDEN 色板
        p.sunAzimuth = 300.0f;
        p.sunElevation = 18.0f;
        p.palette = 3;         // GOLDEN
        p.skySat = 1.05f;
        p.sunGain = 1.0f;
        p.ambient = 1.00f;
        p.fogDensity = 1.05f;
        p.exposure = 0.98f;
    }
    Sanitize();
    if (m_open) {
        m_page = 0;   // 面板开着时切到太阳页，方便继续微调
        m_row = 1;
    }
}

void TuningPanel::AdjustSelected(int dir, Delta& delta) {
    const Page& pg = kPages[m_page];
    const Item& it = pg.items[m_row];
    if (it.flags & kDiscrete) {
        const int count = static_cast<int>(it.hi) + 1;
        int& v = m_params.*(it.i);
        v = (v + dir + count) % count;
    } else {
        float& v = m_params.*(it.f);
        if (it.flags & kWrap360) {
            v = std::fmod(v + static_cast<float>(dir) * it.step, 360.0f);
            if (v < 0.0f) v += 360.0f;
        } else {
            v = std::clamp(v + static_cast<float>(dir) * it.step, it.lo, it.hi);
            // 对齐到步进网格，消除浮点累积噪声（默认值都落在 lo + k*step 上）
            v = it.lo + std::round((v - it.lo) / it.step) * it.step;
            v = std::clamp(v, it.lo, it.hi);
        }
    }
    delta.changed = true;
    if (m_page == kCelPage) delta.celChanged = true;
    Sanitize();
}

TuningPanel::Delta TuningPanel::Update(const Input& input, float deltaSeconds) {
    Delta delta;
    if (m_statusTimer > 0.0f) m_statusTimer = std::max(0.0f, m_statusTimer - deltaSeconds);
    if (!m_open) {
        m_repeatTimer = 0.0f;
        return delta;
    }

    if (input.WasPressed(kVkTab)) {
        m_page = (m_page + 1) % kPageCount;
        m_row = 0;
        m_repeatTimer = 0.0f;
    }
    // Tab 可能已换页：用指针重新取当前页
    const Page* pg = &kPages[m_page];
    if (input.WasPressed(kVkUp)) m_row = (m_row + pg->count - 1) % pg->count;
    if (input.WasPressed(kVkDown)) m_row = (m_row + 1) % pg->count;
    if (m_row >= pg->count) m_row = pg->count - 1;

    // 左右：按下即调一步；按住 0.28 s 后每 0.045 s 连发
    int dir = 0;
    if (input.WasPressed(kVkLeft) || input.WasPressed(kVkRight)) {
        dir = input.WasPressed(kVkLeft) ? -1 : 1;
        m_repeatTimer = 0.0f;
    } else if (input.IsDown(kVkLeft) || input.IsDown(kVkRight)) {
        m_repeatTimer += deltaSeconds;
        if (m_repeatTimer >= 0.28f) {
            dir = input.IsDown(kVkLeft) ? -1 : 1;
            m_repeatTimer = 0.28f - 0.045f;
        }
    } else {
        m_repeatTimer = 0.0f;
    }
    if (dir != 0) AdjustSelected(dir, delta);

    if (input.WasPressed('R')) {   // 复位当前项
        const Item& it = pg->items[m_row];
        const TuningParams& d = Defaults();
        if (it.flags & kDiscrete) {
            m_params.*(it.i) = d.*(it.i);
        } else {
            m_params.*(it.f) = d.*(it.f);
        }
        delta.changed = true;
        if (m_page == kCelPage) delta.celChanged = true;
        Sanitize();
    }

    if (input.WasPressed(kVkF5)) Save();
    if (input.WasPressed(kVkF6)) Load(delta);
    if (input.WasPressed(kVkF7)) {
        ResetAll();
        delta.changed = true;
        delta.celChanged = true;
        m_status = "RESET ALL TO DEFAULTS";
        m_statusTimer = 2.5f;
    }
    return delta;
}

bool TuningPanel::Save() {
    if (m_presetPath.empty()) {
        m_status = "SAVE FAILED: NO PATH";
        m_statusTimer = 2.5f;
        return false;
    }
    std::ofstream out(m_presetPath.c_str(), std::ios::trunc);
    if (!out) {
        m_status = "SAVE FAILED (CANNOT OPEN FILE)";
        m_statusTimer = 2.5f;
        LogWarn("调参预设保存失败: %ls", m_presetPath.c_str());
        return false;
    }
    const TuningParams& p = m_params;
    out << "# StylizedIsland M6 tuning preset (in-engine F5 save / F6 load / F7 reset all)\n";
    out << "palette=" << p.palette << "\n";
    out << std::fixed;
    out.precision(4);
#define SI_WRITE_F(field) out << #field << "=" << p.field << "\n"
    SI_WRITE_F(sunAzimuth);
    SI_WRITE_F(sunElevation);
    SI_WRITE_F(skySat);
    SI_WRITE_F(sunGain);
    SI_WRITE_F(ambient);
    SI_WRITE_F(celSteps);
    SI_WRITE_F(celSoftness);
    SI_WRITE_F(celFloor);
    SI_WRITE_F(fogStart);
    SI_WRITE_F(fogEnd);
    SI_WRITE_F(fogDensity);
    SI_WRITE_F(windStrength);
    SI_WRITE_F(windFreq);
    SI_WRITE_F(bloom);
    SI_WRITE_F(exposure);
    SI_WRITE_F(ssao);
    SI_WRITE_F(ssaoRadius);
    SI_WRITE_F(outline);
    SI_WRITE_F(taaWeight);
    SI_WRITE_F(latticeCell);
    SI_WRITE_F(foamCoverage);
    SI_WRITE_F(swellGain);
    SI_WRITE_F(whitecapBias);
    SI_WRITE_F(shoreRingSpeed);
    SI_WRITE_F(boatRingRadius);
    SI_WRITE_F(boatRingGain);
#undef SI_WRITE_F
    out.close();
    m_status = "SAVED tuning_preset.txt";
    m_statusTimer = 2.5f;
    LogInfo("调参预设已保存: %ls", m_presetPath.c_str());
    return true;
}

bool TuningPanel::Load(Delta& delta) {
    if (m_presetPath.empty()) {
        m_status = "LOAD FAILED: NO PATH";
        m_statusTimer = 2.5f;
        return false;
    }
    std::ifstream in(m_presetPath.c_str());
    if (!in) {
        m_status = "LOAD FAILED (NO tuning_preset.txt)";
        m_statusTimer = 2.5f;
        return false;
    }
    const TuningParams before = m_params;
    int loaded = 0;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq);
        const float val = std::strtof(line.c_str() + eq + 1, nullptr);
        if (key == "palette") {
            m_params.palette = static_cast<int>(std::lround(val));
            ++loaded;
        }
#define SI_READ_F(field) else if (key == #field) { m_params.field = val; ++loaded; }
        SI_READ_F(sunAzimuth)
        SI_READ_F(sunElevation)
        SI_READ_F(skySat)
        SI_READ_F(sunGain)
        SI_READ_F(ambient)
        SI_READ_F(celSteps)
        SI_READ_F(celSoftness)
        SI_READ_F(celFloor)
        SI_READ_F(fogStart)
        SI_READ_F(fogEnd)
        SI_READ_F(fogDensity)
        SI_READ_F(windStrength)
        SI_READ_F(windFreq)
        SI_READ_F(bloom)
        SI_READ_F(exposure)
        SI_READ_F(ssao)
        SI_READ_F(ssaoRadius)
        SI_READ_F(outline)
        SI_READ_F(taaWeight)
        SI_READ_F(latticeCell)
        SI_READ_F(foamCoverage)
        SI_READ_F(swellGain)
        SI_READ_F(whitecapBias)
        SI_READ_F(shoreRingSpeed)
        SI_READ_F(boatRingRadius)
        SI_READ_F(boatRingGain)
#undef SI_READ_F
    }
    if (loaded == 0) {
        m_status = "LOAD FAILED (NO VALID KEYS)";
        m_statusTimer = 2.5f;
        return false;
    }
    Sanitize();
    delta.changed = true;
    const bool celDiff = before.celSteps != m_params.celSteps || before.celSoftness != m_params.celSoftness ||
                         before.celFloor != m_params.celFloor;
    if (celDiff) delta.celChanged = true;
    char buf[64];
    std::snprintf(buf, sizeof(buf), "LOADED tuning_preset.txt (%d KEYS)", loaded);
    m_status = buf;
    m_statusTimer = 2.5f;
    LogInfo("调参预设已读取: %ls（%d 项）", m_presetPath.c_str(), loaded);
    return true;
}

void TuningPanel::BuildPanel(std::string& title, std::vector<HudLine>& lines) const {
    title = "TUNING PANEL  [P]";
    lines.clear();
    const Page& pg = kPages[m_page];
    char buf[160];

    std::snprintf(buf, sizeof(buf), "PAGE %d/%d  %-11s   [TAB]", m_page + 1, kPageCount, pg.name);
    lines.push_back({buf, 0xFFBFF0FFu});
    lines.push_back({"", 0});

    for (int r = 0; r < pg.count; ++r) {
        const Item& it = pg.items[r];
        char val[40];
        FormatValue(it, m_params, val, sizeof(val));
        float pos = 0.0f;
        if (it.flags & kDiscrete) {
            pos = static_cast<float>(std::clamp(m_params.*(it.i), 0, kPaletteCount - 1)) /
                  static_cast<float>(kPaletteCount - 1);
        } else {
            pos = (m_params.*(it.f) - it.lo) / std::max(it.hi - it.lo, 1e-5f);
        }
        const int filled = std::clamp(static_cast<int>(std::lround(pos * 10.0f)), 0, 10);
        char bar[12];
        for (int k = 0; k < 10; ++k) bar[k] = (k < filled) ? '#' : '-';
        bar[10] = '\0';
        std::snprintf(buf, sizeof(buf), "%c %-16s %-10s [%s]", (r == m_row) ? '>' : ' ', it.label, val, bar);
        lines.push_back({buf, (r == m_row) ? 0xFFFFD98Au : 0xFFC8E4FFu});
    }

    lines.push_back({"", 0});
    lines.push_back({"UP/DOWN SELECT  LEFT/RIGHT ADJUST  R RESET", 0xFF8FA8C0u});
    lines.push_back({"TAB PAGE  F5 SAVE  F6 LOAD  F7 RESET ALL", 0xFF8FA8C0u});
    lines.push_back({"TIME PRESET: 1 MORNING / 2 NOON / 3 DUSK", 0xFF8FA8C0u});
    if (m_statusTimer > 0.0f && !m_status.empty()) lines.push_back({m_status, 0xFF9AE6B4u});
}

}  // namespace si
