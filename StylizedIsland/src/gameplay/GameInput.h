#pragma once
// ─────────────────────────────────────────────────────────────
// GameInput — 玩法动作映射层（A-02）
// 职责：把键鼠/手柄原始输入映射成"玩法动作"，供 PlayerController / BoatController /
//       Camera / GameSession / NavOverlay 消费；屏蔽底层 VK 码，后续 A-02 可选接入 XInput。
// 键位（WORKSTREAMS §4.4）：
//   步行：WASD 移动 / Shift 跑 / RMB 环绕 / 滚轮推拉 / E 交互·上下船 / M 海图 / C 切相机
//   航行：W/S 油门 / A/D 舵 / RMB 环视 / 滚轮拉远 / E 下船 / M 海图 / C 切相机
//   海图打开时：M / Esc 关闭；方向键平移 / 滚轮缩放 / 左键放钉 / 右键删钉
//   Esc：先关海图/取消，其次退出（由 main 主循环兜底）
// 本阶段（A-02）：只做动作映射 + GameSession 内 mapOpen 状态机；不驱动角色/船/相机。
// ─────────────────────────────────────────────────────────────
#include "gameplay/GameContract.h"

namespace si {

class Input;

// 玩法动作（A-02；后续按路线 A 议题扩）
struct GameActions {
    // 移动轴：[-1,1]，x = 右（+X），z = 前（-Z 北）
    float moveX = 0.0f;
    float moveZ = 0.0f;
    // 视角增量：像素/度（RMB 按住时消费）
    float lookDeltaX = 0.0f;
    float lookDeltaY = 0.0f;
    // 滚轮：正负 = 推拉
    float zoom = 0.0f;

    bool sprint = false;        // Shift 按住
    bool interactPressed = false;   // E 边沿：交互 / 上下船
    bool toggleMapPressed = false;  // M 边沿
    bool toggleCameraPressed = false;// C 边沿：Orbit <-> Follow
    bool backPressed = false;        // Esc 边沿
    bool resetPressed = false;      // R 边沿（回最近存档点 / 相机复位）
};

class GameInput {
public:
    // 每帧调用：把底层 Input 翻译成 GameActions（不消费 mapOpen，mapOpen 由 GameSession 管）
    GameActions Poll(const Input& raw, bool mapOpen) const;
};

}  // namespace si
