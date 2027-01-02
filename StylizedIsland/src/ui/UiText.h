#pragma once
// ─────────────────────────────────────────────────────────────
// UiText — 界面中文文案（UTF-8）唯一来源（路线 C）
//   · 所有上屏文字（HUD 调试面板 / 罗盘 / 交互提示 / 事件横幅 / 海图）都从这里取，不在各 .cpp 里散写中文；
//   · 新增文案：往下面 SI_UI_STRINGS 列表里加一行 X(名字, "文本")——BitmapFont 启动时按 Vocabulary()
//     统一收集汉字字形（新增的字自动进图集，不需要另行注册）；
//   · 只能用静态字面量（Vocabulary() 在编译期把全部字面量拼成一个串）；格式化串照旧交给 snprintf；
//   · ASCII（数字 / 键名 M、ESC、WASD / 缩写 TAA、SSAO、ACES / 硬件名）仍走内嵌 5×7 点阵；
//     汉字由 BitmapFont 用 GDI（宋体 12/16/24 px 点阵，非抗锯齿）光栅化后并入同一张图集。
// ─────────────────────────────────────────────────────────────

#include <cstring>

#define SI_UI_STRINGS(X)                                                                              \
    /* ── HUD 调试面板（Renderer::ComposeHudData） ── */                                                \
    X(HudTitle, "风之屿  /  赛璐璐海岛 · 卡通阴影 + TAA + 描边 + SSAO + 泛光 + ACES")                   \
    X(HudAdapter, "显卡 : ")                                                                          \
    X(HudRes, "分辨率 : %ux%u  垂直同步 %s  运行 %.1f 秒")                                            \
    X(HudFps, "帧率 : %.1f   处理器 %.2f 毫秒")                                                       \
    X(HudGpu, "渲染 : %.2f 毫秒   显存 %d MB")                                                       \
    X(HudGpuOnly, "渲染 : %.2f 毫秒")                                                                 \
    X(HudPass, "  - %s  %.2f 毫秒")                                                                   \
    X(HudTris, "三角形 : %u  (地形 %u  植被 %u  道具 %u)  绘制调用 : %u")                             \
    X(HudPost, "后处理 : 抗锯齿 %s  环境光遮蔽 %s  泛光 %s  ACES  HDR16F")                            \
    X(HudAudio, "音效 : %s（13 种事件音 · 主音量 45%%）")                                             \
    X(HudVeg, "植被 : 树 %u  灌木 %u  岩石 %u  草 %u")                                                \
    X(HudProp, "道具 : %u 实例  %u 网格  小船 %u  描边 %s")                                           \
    X(HudHero, "角色 : 动画 %s")                                                                      \
    X(HudBattle, "战斗 : 灵珠 %u / %u   蓝色史莱姆 剩余 %u   移速 ×%.2f")                            \
    X(HudCam, "镜头 : 距离 %.0f 米  偏航 %.0f  俯仰 %.0f")                                            \
    X(HudDemoNav, "导航 : 演示界面  (M 海图 / ESC 关闭)")                                             \
    X(HudKeyCam, "游玩 : WASD 移动 / Shift 冲刺 / 鼠标 视角 / 滚轮 推拉 / E 交互 / J·左键 攻击 / R 回存档点 / TAB 漫游镜头") \
    X(HudKeyMisc, "M 海图 / F1 面板 / V 垂直同步 / O 描边 / B 泛光 / N 环境光遮蔽 / T 抗锯齿 / F9 重建设备 / ESC 关闭海图或退出") \
    /* ── P0.5 漫游镜头（Tab 开关；徽标 + 操作行 + F1 面板读数） ── */                              \
    X(RoamBadge, "漫游镜头")                                                                          \
    X(RoamKeys, "漫游 : WASD 平移 / Shift 加速 / Q 降 E 升 / 拖拽旋转 / 滚轮推拉 / R 复位 / TAB 返回游玩") \
    X(HudCamRoam, "镜头 : 漫游  位置 %.1f / %.1f / %.1f  偏航 %.1f  俯仰 %.1f  距离 %.1f")             \
    X(On, "开")                                                                                       \
    X(Off, "关")                                                                                      \
    /* 逐 Pass 名称（Renderer 的 BeginPass 传的是英文大写，显示时映射成中文短名） */                      \
    X(PassShadow, "阴影")                                                                             \
    X(PassSky, "天空")                                                                                \
    X(PassTerrain, "地形")                                                                            \
    X(PassProp, "道具")                                                                               \
    X(PassDebris, "碎石")                                                                             \
    X(PassOutline, "描边")                                                                            \
    X(PassVeg, "植被")                                                                                \
    X(PassWater, "水面")                                                                              \
    X(PassCloud, "云团")                                                                              \
    X(PassTaa, "抗锯齿")                                                                              \
    X(PassSsao, "环境光")                                                                             \
    X(PassBloom, "泛光")                                                                              \
    X(PassPost, "合成")                                                                               \
    X(PassHud, "界面")                                                                                \
    /* ── 罗盘带 / 屏外目标箭头（C-02 / C-03） ── */                                                    \
    X(DirN, "北")                                                                                     \
    X(DirNE, "东北")                                                                                  \
    X(DirE, "东")                                                                                     \
    X(DirSE, "东南")                                                                                  \
    X(DirS, "南")                                                                                     \
    X(DirSW, "西南")                                                                                  \
    X(DirW, "西")                                                                                     \
    X(DirNW, "西北")                                                                                  \
    X(Hdg, "航向 %03d  %s")                                                                           \
    X(ObjDist, "目标 %.0f 米")                                                                        \
    /* ── 交互提示（C-03） ── */                                                                       \
    X(PromptKey, "[E] ")                                                                              \
    X(PromptBoard, "上船")                                                                            \
    X(PromptLand, "下船")                                                                             \
    X(PromptLight, "点灯")                                                                            \
    X(PromptBreak, "击碎")                                                                            \
    X(PromptPush, "推动")                                                                             \
    X(PromptAltar, "启动神祠")                                                                        \
    X(PromptUse, "交互")                                                                              \
    /* ── P2 V-13：顶部目标引导行（罗盘下方，随 GameFlow 阶段切换） ── */                              \
    X(ObjectivePrefix, "当前目标 : ")                                                                 \
    X(ObjectiveIntro, "登岛  -  神社之岛")                                                            \
    X(ObjectiveLantern, "点亮石灯")                                                                   \
    X(ObjectiveRock, "击碎挡路的岩石")                                                                \
    X(ObjectiveBlock, "把石块推到石座凹槽")                                                           \
    X(ObjectiveSummit, "登上山顶的鸟居")                                                              \
    X(ObjectiveAltar, "前往山顶神祠，启动祈愿装置")                                                   \
    X(ObjectiveClear, "第一关通关")                                                                   \
    X(ObjectiveLeave, "乘船离岛")                                                                     \
    /* ── P2 V-14 开场运镜：字幕 + 首操作提示 + 跳过提示（淡入黑场由叠层绘制） ── */                       \
    X(IntroTitle, "神社之岛  -  第一关  登岛")                                                        \
    X(IntroHint, "WASD 移动  /  E 交互  /  J 攻击  /  Tab 漫游镜头")                                 \
    X(IntroSkip, "任意键  跳过")                                                                      \
    /* ── P2 V-15 登顶结算：金色横幅 + 结算面板（用时 / 收集 / 石灯） ── */                                \
    X(ResultTitle, "第一关通关")                                                                      \
    X(ResultTime, "用时   %02u 分 %04.1f 秒")                                                         \
    X(ResultCollected, "收集   %u / %u")                                                              \
    X(ResultLantern, "石灯   %s")                                                                     \
    X(ResultSlime, "支线灵珠   %u / %u")                                                              \
    X(ResultLit, "已点亮")                                                                            \
    X(ResultUnlit, "未点亮")                                                                          \
    X(ResultClose, "[E] 关闭   -   [R] 重新开始本关")                                                 \
    /* ── 岛屿名 / 事件横幅（C-03） ── */                                                              \
    X(Isle1, "神社之岛")                                                                              \
    X(Isle2, "渔村之岛")                                                                              \
    X(Isle3, "雪泉之岛")                                                                              \
    X(IsleUnknown, "未知岛屿")                                                                        \
    X(BannerNewIsland, "发现新岛  -  %s")                                                             \
    X(BannerSummit, "登顶成功")                                                                       \
    X(BannerCollected, "收集  %d / 8")                                                                \
    X(BannerCollectedOne, "已收集")                                                                   \
    X(BannerSaved, "已存档")                                                                          \
    X(BannerObjective, "目标已更新")                                                                  \
    X(BannerLantern, "石灯已点亮")                                                                    \
    X(BannerRock, "岩石已击碎")                                                                       \
    X(BannerBlock, "石块已推动")                                                                      \
    X(BannerInteract, "已交互")                                                                       \
    X(BannerSlimeReward, "击败蓝色史莱姆  -  获得灵珠  ×%d")                                          \
    X(BannerSlimeOutfit, "四颗灵珠集齐  -  解锁新外观：灵珠神装")                                     \
    X(BannerAltar, "神祠装置已启动")                                                                  \
    X(BannerAltarNeed, "神祠装置尚未响应：先集齐全部收集物（%u / %u）")                               \
    /* ── 全屏海图（C-04 / C-05） ── */                                                                \
    X(ChartTitle, "航海图  /  %s")                                                                    \
    X(ChartClose, "M / ESC  关闭")                                                                    \
    X(ChartFooter, "上方为北  -  等高线 = 海拔  /  等深线 = 海深")                                    \
    X(ChartLoading, "海图数据加载中 ...")                                                             \
    X(ChartPlaceholder, "占位  -  岛屿地图尚未就绪")                                                  \
    X(ChartNorth, "北")                                                                               \
    X(ChartScale, "100 米")                                                                           \
    X(ChartIslandRow, "岛屿 #%u   %s")                                                                \
    X(ChartSailing, "航行中")                                                                         \
    X(ChartOnFoot, "步行中")                                                                          \
    X(ChartZoomRow, "缩放  %.2fX    幅宽  %.0f 米")                                                   \
    X(ChartProgressCollect, "收集  %u / %u")                                                          \
    X(ChartProgressLandmark, "地标  %u / %u")                                                         \
    X(ChartObjective, "目标")                                                                         \
    X(ChartDistance, "距离  %5.0f 米")                                                                \
    X(ChartBearing, "方位  %03d  %s")                                                                 \
    X(ChartTargetIsland, "目标岛屿  #%d")                                                             \
    X(ChartYourPos, "你的位置")                                                                       \
    X(ChartPosRow, "X %+6.0f 米    Z %+6.0f 米")                                                      \
    X(ChartLegend, "图例")                                                                            \
    X(LegendLand, "陆地")                                                                             \
    X(LegendContour, "等高线 / 等深线")                                                               \
    X(LegendFog, "迷雾  -  未探索")                                                                   \
    X(LegendYou, "你在这里")                                                                          \
    X(LegendBoat, "小船")                                                                             \
    X(LegendObjective, "目标")                                                                        \
    X(LegendPin, "图钉  (最多 8 个)")                                                                 \
    X(ChartPins, "图钉   %u / 8")                                                                     \
    X(ChartHint1, "左键 放钉  /  拖动 平移  /  右键 删钉")                                            \
    X(ChartHint2, "滚轮 缩放 0.5 - 3X  /  方向键 平移")                                               \
    /* ── 海图上的地标 / 标记标签 ── */                                                                \
    X(TagSummit, "山顶")                                                                              \
    X(TagDock, "码头")                                                                                \
    X(TagLantern, "石灯")                                                                             \
    X(TagBridge, "木桥")                                                                              \
    X(TagSpring, "泉水")                                                                              \
    X(TagLookout, "瞭望台")                                                                           \
    X(TagCave, "洞穴")                                                                                \
    X(TagShrine, "神社")                                                                              \
    X(TagMark, "地标")                                                                                \
    X(MapBoat, "小船")                                                                                \
    X(MapObjective, "目标")                                                                           \
    X(MapYou, "你在这里")

namespace si {
namespace UiText {

#define SI_UI_DEFINE(name, literal) inline constexpr const char* name = literal;
SI_UI_STRINGS(SI_UI_DEFINE)
#undef SI_UI_DEFINE

// 全部界面文字（编译期拼接）：BitmapFont 启动时按它收集汉字字形；字面量首尾相接即可（UTF-8 自同步）
inline const char* Vocabulary() {
    return
#define SI_UI_CONCAT(name, literal) literal " "
        SI_UI_STRINGS(SI_UI_CONCAT)
#undef SI_UI_CONCAT
        ;
}

// GpuProfiler 的 Pass 名（英文大写）→ 中文短名；未知名字原样返回
inline const char* PassLabel(const char* english) {
    if (!english) return "";
    struct Entry {
        const char* en;
        const char* zh;
    };
    static constexpr Entry kTable[] = {
        {"SHADOW", PassShadow}, {"SKY", PassSky},       {"TERRAIN", PassTerrain}, {"PROP", PassProp},
        {"DEBRIS", PassDebris}, {"OUTLINE", PassOutline}, {"VEG", PassVeg},     {"WATER", PassWater},
        {"CLOUD", PassCloud},   {"TAA", PassTaa},       {"SSAO", PassSsao},       {"BLOOM", PassBloom},
        {"POST", PassPost},     {"HUD", PassHud},
    };
    for (const Entry& e : kTable) {
        if (std::strcmp(e.en, english) == 0) return e.zh;
    }
    return english;
}

}  // namespace UiText
}  // namespace si
