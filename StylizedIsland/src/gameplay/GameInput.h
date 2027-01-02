#pragma once
// ─────────────────────────────────────────────────────────────
// GameInput — 玩法动作映射层（A-02）
// 职责：把键鼠/手柄原始输入映射成"玩法动作"，供 PlayerController / BoatController /
//       Camera / GameSession / NavOverlay 消费；屏蔽底层 VK 码，后续 A-02 可选接入 XInput。
// 键位（WORKSTREAMS §4.4 + P0.5 漫游镜头）：
//   步行：WASD 移动 / Shift 跑 / 鼠标移动 视角（原神式自由视角，Camera 直接读 Input）/ 滚轮推拉 / E 交互·上下船 / M 海图 / R 回存档点
//   航行：W/S 油门 / A/D 舵 / 鼠标移动 视角（闲置 2.2 s 回正船尾）/ 滚轮拉远 / E 下船 / M 海图 / R 回存档点
//   漫游（Tab 开/关）：所有游玩动作冻结（本层不输出 move/interact/map/reset），
//       只留 roamTogglePressed（Tab）与 backPressed（Esc，由 main 的 HandleBack 分层处理）；
//       相机按键（WASD/Shift/QE/拖拽/滚轮/R）由 Camera::UpdateOrbit 直接读原始输入
//   海图打开时：M / Esc 关闭；方向键平移 / 滚轮缩放 / 左键放钉 / 右键删钉；Tab 忽略
//   Esc：先关海图 → 再退漫游 → 最后退出（由 main 主循环经 Renderer::HandleBack 兜底）
// ─────────────────────────────────────────────────────────────
#include "gameplay/GameContract.h"

namespace si {

class Input;

// P0.5：漫游镜头开关（VK_TAB）。集中在此常量，改键只改这一处
inline constexpr int kRoamToggleVk = 0x09;   // VK_TAB

// 玩法动作（A-02；后续按路线 A 议题扩）
struct GameActions {
    // 移动轴：[-1,1]，x = 右（+X），z = 前（-Z 北）
    float moveX = 0.0f;
    float moveZ = 0.0f;
    // 视角增量：像素（契约字段保留；实际由 Camera::UpdateFollow 直接读 Input::MouseDeltaX/Y）
    float lookDeltaX = 0.0f;
    float lookDeltaY = 0.0f;
    // 滚轮：正负 = 推拉
    float zoom = 0.0f;

    bool sprint = false;        // Shift 按住
    bool jumpPressed = false;   // Space 边沿：地面起跳（空中/水中忽略）
    bool interactPressed = false;   // E 边沿：交互 / 上下船
    bool toggleMapPressed = false;  // M 边沿
    bool backPressed = false;        // Esc 边沿
    bool resetPressed = false;      // R 边沿（回最近存档点 / 漫游中改为相机复位，由 Camera 读原始 R）
    bool roamTogglePressed = false; // P0.5：Tab 边沿（漫游镜头开/关；是否允许由 GameSession 判定）
    bool attackPressed = false;     // 批次32：J / 鼠标左键 边沿：主角近战攻击（冷却由 GameSession 管）
};

class GameInput {
public:
    // 每帧调用：把底层 Input 翻译成 GameActions（不消费 mapOpen，mapOpen 由 GameSession 管）
    // P0.5：roam = true 时只输出 roamTogglePressed / backPressed，所有游玩动作保持零值
    //      （角色/船/计时不动；键位两套互斥）
    GameActions Poll(const Input& raw, bool mapOpen, bool roam) const;
};

}  // namespace si
