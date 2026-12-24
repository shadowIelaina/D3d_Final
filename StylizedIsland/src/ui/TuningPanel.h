#pragma once
// M6 HUD 调参面板：
//   · TuningParams 集中保存全部可调参数（太阳 / 色板 / Cel 色阶 / 雾 / 风 / 后处理 / 水面）
//   · 键盘导航：P 开关面板；面板打开时 Tab 翻页、上下选行、左右调值（按住连发）、R 复位当前项、
//     F5 存预设 / F6 读预设 / F7 全部复位；1/2/3 时段预设（晨 / 午 / 黄昏）在任意时刻可用
//   · BuildPanel 把当前页排成右侧 HUD 文本（5×7 点阵只支持 ASCII）
//   · Renderer 每帧读取 Params() 写入 PerFrameConstants；Cel 参数单独返回 celChanged 触发 Ramp LUT 重烘
#include <string>
#include <vector>

#include "core/Input.h"
#include "ui/Hud.h"

namespace si {

// 所有字段的默认值 = M5b 实机确认过的常量（默认状态下画面与 M5b 完全一致）
struct TuningParams {
    // 太阳 / 色板
    float sunAzimuth = 41.25f;    // 度（默认 0.72 rad）
    float sunElevation = 42.4f;   // 度（默认 0.74 rad ≈ 42.4°）
    int palette = 0;              // 0 CLEAR / 1 VIVID / 2 PASTEL / 3 GOLDEN / 4 TWILIGHT
    float skySat = 1.0f;          // 天空饱和度倍率 0.50..1.60
    float sunGain = 1.0f;         // 阳光强度倍率（sunDirection.w）0.40..2.00
    float ambient = 1.0f;         // 环境光强度倍率（sunColor.a）0.40..2.00
    // Cel 色阶（第 0 行 Ramp LUT 重烘）
    float celSteps = 3.0f;        // 2..5 阶
    float celSoftness = 1.0f;     // 边界柔边倍率 0.40..2.00
    float celFloor = 0.34f;       // 暗部底值 0.12..0.50
    // 雾 / 风
    float fogStart = 260.0f;      // 米 60..700
    float fogEnd = 1200.0f;       // 米 500..2600
    float fogDensity = 0.90f;     // 0.00..2.00
    float windStrength = 0.60f;   // 0.00..1.50
    float windFreq = 0.70f;       // 0.00..1.50
    // 后处理 / 描边 / TAA
    float bloom = 0.38f;          // 0.00..1.20
    float exposure = 0.92f;       // 0.40..1.80
    float ssao = 0.80f;           // 0.00..1.50
    float ssaoRadius = 1.0f;      // 0.30..2.50
    float outline = 0.85f;        // 全屏描边强度 0.00..1.50
    float taaWeight = 0.90f;      // TAA 历史权重 0.50..0.97
    // 水面（Water.hlsl 的 waterParams / waterParams2 + 船泡沫环 waterFx）
    float latticeCell = 1.0f;     // 泡沫格网胞元倍率（1 = 34 m）0.50..2.00
    float foamCoverage = 0.0f;    // 泡沫覆盖偏移 -0.40..+0.40（正 = 格网更密）
    float swellGain = 1.0f;       // 涌浪色带增益 0.00..2.00
    float whitecapBias = 0.0f;    // 白浪偏置 -0.50..+0.50（正 = 更多白浪）
    float shoreRingSpeed = 1.0f;  // 岸线泡沫环速度 0.0..3.0
    float boatRingRadius = 1.0f;  // 船泡沫环半径倍率 0.50..2.00
    float boatRingGain = 1.0f;    // 船泡沫环强度 0.00..1.50
};

class TuningPanel {
public:
    struct Delta {
        bool changed = false;     // 任意参数变化（Renderer 每帧直接读 Params，无需逐项通知）
        bool celChanged = false;  // Cel 参数变化 → Renderer 需重烘 Ramp LUT
    };

    TuningPanel();

    void Toggle() {
        m_open = !m_open;
        m_repeatTimer = 0.0f;
    }
    bool Open() const { return m_open; }
    void Close() { m_open = false; }

    // 预设文件路径（exe 目录下 tuning_preset.txt）
    void SetPresetPath(std::wstring path) { m_presetPath = std::move(path); }
    const std::wstring& PresetPath() const { return m_presetPath; }

    // 时段预设：0 = MORNING / 1 = NOON / 2 = DUSK（1/2/3 键调用，任意时刻可用）
    void ApplyTimePreset(int which);
    void ResetAll();

    // 面板打开时处理 Tab / 方向键 / R / F5 / F6 / F7（每帧调用；面板关闭时只推进状态提示计时）
    Delta Update(const Input& input, float deltaSeconds);

    // 右侧面板文本（title + lines）
    void BuildPanel(std::string& title, std::vector<HudLine>& lines) const;

    const TuningParams& Params() const { return m_params; }
    TuningParams& MutableParams() { return m_params; }
    static const TuningParams& Defaults();

private:
    bool Save();
    bool Load(Delta& delta);
    void Sanitize();
    void AdjustSelected(int dir, Delta& delta);

    TuningParams m_params;
    bool m_open = false;
    int m_page = 0;
    int m_row = 0;
    float m_repeatTimer = 0.0f;
    std::string m_status;      // 最近一次保存/读取结果（底部显示数秒）
    float m_statusTimer = 0.0f;
    std::wstring m_presetPath;
};

}  // namespace si
