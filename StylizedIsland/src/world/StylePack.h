#pragma once
// 风格包（路线 B / B-04）：把现版硬编码的 Ramp 8 行渐变、天空、海水、植被密度
// 参数化为可切换数据。三套预设：
//   shrine       —— 等价现版（默认，逐字节对齐 RampBaker::BuildPixels）
//   fishing_village —— 新风格 1（暖木色、偏橙黄昏）
//   snow_hotspring —— 新风格 2（冷青、偏冬）
// 约定：shrine 预设必须与 RampBaker::BuildPixels 的硬编码值完全一致，否则首岛外观漂移。
// 渲染侧（路线 A）只负责把 StylePack 字段写进 pfc / 着色器；本类不做任何 GPU 操作。
#include <array>

namespace si {

// 一行渐变：t=0（底部）→ t=1（顶部），RGB 各分量独立插值
struct GradientRow {
    std::array<float, 3> rgbBottom;   // t=0 颜色
    std::array<float, 3> rgbTop;      // t=1 颜色
};

// Cel 三级色阶（V-23）：一行 RGB = 三级，逐通道独立成阶（阶跃全是 SoftStep，保持卡通分段感）
//   R 亮部    —— 直射光走的原 Cel 三阶（默认值即改前硬编码，亮部观感不变）
//   G 阴影部  —— CSM 影里的两档转折（相对原环境光当量的倍率，<1 更暗、>1 更亮）
//   B 闭塞暗部 —— 背光 + 被遮挡才走的最暗一档（比阴影部更深更冷）
struct CelRamp {
    // R：亮部（原三阶）
    float baseLuminance = 0.34f;       // 暗部起步亮度（现版 0.34）
    float step1Amp = 0.30f, step1Pos = 0.36f, step1Soft = 0.035f;
    float step2Amp = 0.28f, step2Pos = 0.66f, step2Soft = 0.030f;
    float step3Amp = 0.08f, step3Pos = 0.93f, step3Soft = 0.020f;
    // G：阴影部（两档，幅度小 → 阴影里也有体积与转折；上限 1.0 = 不越过原环境光当量）
    float shadeBase = 0.64f;
    float shadeStep1Amp = 0.24f, shadeStep1Pos = 0.40f, shadeStep1Soft = 0.055f;
    float shadeStep2Amp = 0.12f, shadeStep2Pos = 0.72f, shadeStep2Soft = 0.045f;
    // B：闭塞暗部（最暗一档，扁而深，只在背光侧启用）
    float occBase = 0.40f;
    float occStep1Amp = 0.14f, occStep1Pos = 0.50f, occStep1Soft = 0.060f;
    float occStep2Amp = 0.08f, occStep2Pos = 0.82f, occStep2Soft = 0.050f;
};

// 天空 / 雾 / 光照
struct SkyPack {
    std::array<float, 3> zenithColor;     // 天顶
    std::array<float, 3> horizonColor;    // 地平线
    std::array<float, 3> sunColor;
    std::array<float, 3> ambientColor;
    float fogDensity = 0.0008f;
};

// 海水调色
struct WaterPack {
    std::array<float, 3> shallowColor;    // 浅碧（现版 0.46, 0.86, 0.82）
    std::array<float, 3> deepColor;       // 深蓝（现版 0.03, 0.20, 0.56）
};

// 植被散布参数（对齐 Vegetation::Scatter 硬编码阈值）
struct VegetationPack {
    // 阔叶树：海拔上下限 + 散布概率
    float treeHMin = 3.4f, treeHMax = 33.0f;
    float treeDensity = 1.0f;            // 密度倍率（现版 1.0）
    // 灌木
    float bushHMin = 2.6f, bushHMax = 36.0f;
    float bushDensity = 1.0f;
    // 岩石
    float rockHMin = -2.2f, rockHMax = 44.0f;
    float rockDensity = 1.0f;
    // 草簇
    float grassHMin = 2.9f, grassHMax = 30.0f;
    float grassDensity = 1.0f;
};

struct StylePack {
    const char* id = "shrine";

    // Ramp 8 行（行号约定见 RampBaker.h）：
    //   0 Cel / 1 海水 / 2 草地 / 3 沙滩 / 4 岩石 / 5 岩崖 / 6 树冠 / 7 树皮
    CelRamp cel;
    GradientRow water;     // 行 1（= waterPack 的 shallow/deep）
    GradientRow grass;     // 行 2
    GradientRow beach;     // 行 3
    GradientRow rock;      // 行 4
    GradientRow cliff;     // 行 5
    GradientRow canopy;    // 行 6
    GradientRow bark;      // 行 7

    SkyPack sky;
    WaterPack waterColor;
    VegetationPack vegetation;

    // 预设工厂：shrine 等价现版
    static StylePack Shrine();
    // 新风格（B-04 后两套，CP3 交付；此处先留接口，占位为 shrine 副本）
    static StylePack FishingVillage();
    static StylePack SnowHotspring();

    // 按 id 取预设（"shrine" / "fishing_village" / "snow_hotspring"）；未知回退 shrine
    static StylePack FromId(const char* id);
};

}  // namespace si
