#include "world/StylePack.h"

#include <cstring>

namespace si {

StylePack StylePack::Shrine() {
    StylePack sp;
    sp.id = "shrine";

    // ── Cel 行 0（逐字抄 RampBaker.cpp case 0，V-23 起为三级色阶的三通道）──
    sp.cel = CelRamp{};   // 默认值即现版：亮部 0.34 / 0.30@0.36 / 0.28@0.66 / 0.08@0.93，
                          // 阴影部 0.64 / 0.24@0.40 / 0.12@0.72，闭塞暗部 0.40 / 0.14@0.50 / 0.08@0.82

    // ── 行 1 海水（case 1）：浅碧 0.46,0.86,0.82 → 深蓝 0.03,0.20,0.56 ──
    sp.water = GradientRow{{0.46f, 0.86f, 0.82f}, {0.03f, 0.20f, 0.56f}};
    sp.waterColor = WaterPack{{0.46f, 0.86f, 0.82f}, {0.03f, 0.20f, 0.56f}};

    // ── 行 2 草地（case 2）：0.16,0.44,0.24 → 0.58,0.78,0.30 ──
    sp.grass = GradientRow{{0.16f, 0.44f, 0.24f}, {0.58f, 0.78f, 0.30f}};

    // ── 行 3 沙滩（case 3）：0.74,0.66,0.48 → 0.97,0.90,0.74 ──
    sp.beach = GradientRow{{0.74f, 0.66f, 0.48f}, {0.97f, 0.90f, 0.74f}};

    // ── 行 4 岩石（case 4）：v 0.42→0.80，乘 0.99/0.97/0.95 ──
    // 注意现版是灰阶 v 乘系数；这里直接用底部/顶部 RGB 等价表示
    sp.rock = GradientRow{{0.42f * 0.99f, 0.42f * 0.97f, 0.42f * 0.95f},
                          {0.80f * 0.99f, 0.80f * 0.97f, 0.80f * 0.95f}};

    // ── 行 5 岩崖（case 5）：v 0.34→0.70，乘 0.98/0.95/0.93 ──
    sp.cliff = GradientRow{{0.34f * 0.98f, 0.34f * 0.95f, 0.34f * 0.93f},
                           {0.70f * 0.98f, 0.70f * 0.95f, 0.70f * 0.93f}};

    // ── 行 6 树冠（case 6）：0.20,0.55,0.26 → 0.82,0.92,0.38 ──
    sp.canopy = GradientRow{{0.20f, 0.55f, 0.26f}, {0.82f, 0.92f, 0.38f}};

    // ── 行 7 树皮（default）：0.28,0.20,0.15 → 0.58,0.46,0.36 ──
    sp.bark = GradientRow{{0.28f, 0.20f, 0.15f}, {0.58f, 0.46f, 0.36f}};

    // ── 天空（取现版 SkyPass 近似值；B-04 只落数据，渲染侧由 A 接线）──
    sp.sky = SkyPack{};
    sp.sky.zenithColor = {0.30f, 0.55f, 0.90f};
    sp.sky.horizonColor = {0.72f, 0.85f, 0.95f};
    sp.sky.sunColor = {1.00f, 0.96f, 0.85f};
    sp.sky.ambientColor = {0.45f, 0.55f, 0.65f};
    sp.sky.fogDensity = 0.0008f;

    // ── 植被（默认值即现版 Vegetation::Scatter 硬编码阈值）──
    sp.vegetation = VegetationPack{};   // 默认值已逐一对齐 Scatter

    return sp;
}

StylePack StylePack::FishingVillage() {
    // 占位：先与 shrine 一致，CP3 再调暖色/黄昏参数
    StylePack sp = Shrine();
    sp.id = "fishing_village";
    return sp;
}

StylePack StylePack::SnowHotspring() {
    // 占位：先与 shrine 一致，CP3 再调冷青/冬季参数
    StylePack sp = Shrine();
    sp.id = "snow_hotspring";
    return sp;
}

StylePack StylePack::FromId(const char* id) {
    if (id != nullptr) {
        if (std::strcmp(id, "fishing_village") == 0) return FishingVillage();
        if (std::strcmp(id, "snow_hotspring") == 0) return SnowHotspring();
    }
    return Shrine();   // 默认/未知回退 shrine
}

}  // namespace si
