#pragma once
// 相机：默认 Follow 跟拍（P0 V-03）；P0.5 漫游镜头（Tab）切到 Orbit 自由相机：
// 支持键盘平移/升降、鼠标拖拽旋转、滚轮推拉、R 回进入机位。
// 约定 LH（左手坐标系），矩阵行主序，与 HLSL 的 row_major + mul(v, M) 一致。
#include <DirectXMath.h>

namespace si {

class Input;

class Camera {
public:
    enum class Mode : uint8_t { Orbit = 0, Follow = 1 };   // Orbit 只在漫游镜头中启用（P0.5）

    void Reset();

    // 每帧调用：处理输入并更新内部状态
    void Update(const Input& input, float deltaSeconds, float aspect);

    // A-03：Follow 模式下每帧外部注入目标点（世界坐标）
    void SetFollowTarget(const DirectX::XMFLOAT3& worldPos) { m_followTarget = worldPos; }
    // A-03 航行拉远：外部注入"当前目标朝向 yaw"（角色/船 yaw），用于松手回正到目标背后
    void SetFollowHeading(float worldYaw) { m_headingYaw = worldYaw; }
    // 第三人称转向修复：步行态是否有移动输入。移动中相机不自动回正到角色背后——
    // 否则"相机相对移动"会把相机回正反馈进输入方向，按住 A/D 变成绕圈；停步/站立/交互后再回正
    void SetFollowMoving(bool moving) { m_followMoving = moving; }
    // A-03 航行拉远：true = 航行模式（拉远 + 高俯视），false = 步行模式
    void SetFollowBoating(bool boating) {
        // boating 状态切换时，强制重新初始化 Follow 距离/pitch/yaw（不依赖 SetMode）
        if (m_boating != boating) {
            m_boating = boating;
            if (m_mode == Mode::Follow) {
                m_followPitch = boating ? 0.30f : 0.27f;
                m_followDistance = boating ? 15.0f : 6.0f;
                m_followYaw = m_headingYaw + 3.14159265f;  // 直接对准目标背后
            }
        }
    }
    // P0 V-03：默认 Follow 相机 —— 直接切到目标正后方并对准默认俯仰/视距（R 回存档点后复位用）；
    // 不再经过 Orbit 全景（Orbit 仅保留给过渡期的 C 键/后续漫游镜头）
    void SnapFollowBehind(float headingYaw, bool boating);
    void SetMode(Mode mode);
    Mode GetMode() const { return m_mode; }

    // ── P0.5 漫游镜头（Tab）：从当前 Follow 机位无缝接管 Orbit，退出原位恢复 Follow ──
    // target = 角色胸口 (pp.y+1.6) 或船中心 (bp.y+1.0)；followYaw/Pitch/Dist 取自当前 Follow 状态
    void EnterRoamFromFollow(const DirectX::XMFLOAT3& target, float followYaw, float followPitch,
                             float followDist);
    // 漫游中 R：回到进入漫游时的机位（不涉及存档点）
    void ResetRoamHome();
    // 退出漫游：回到进入前的 Follow 状态（m_follow* 未被 UpdateOrbit 改动 → 原位恢复，无跳镜）
    void ExitRoamToFollow();

    DirectX::XMMATRIX View() const;
    DirectX::XMMATRIX Proj() const;          // 含 TAA 亚像素抖动
    DirectX::XMMATRIX ViewProj() const;      // 含 TAA 亚像素抖动（场景渲染用）
    DirectX::XMMATRIX ViewProjNoJitter() const;  // 未抖动（TAA 历史重投影用）

    // TAA：投影矩阵 NDC 亚像素抖动（±0.5 px → ±1/宽、±1/高，单位 NDC）
    void SetJitter(float ndcX, float ndcY) { m_jitterX = ndcX; m_jitterY = ndcY; }

    DirectX::XMFLOAT3 Position() const;
    DirectX::XMFLOAT3 Forward() const;

    float NearZ() const { return m_near; }
    float FarZ() const { return m_far; }
    float FovY() const { return m_fovY; }
    float Aspect() const { return m_aspect; }
    float Distance() const { return m_distance; }
    float Yaw() const { return m_yaw; }
    float Pitch() const { return m_pitch; }
    // 调试 getter
    bool Boating() const { return m_boating; }
    float HeadingYaw() const { return m_headingYaw; }
    const DirectX::XMFLOAT3& Target() const { return m_target; }

private:
    DirectX::XMFLOAT3 EyePosition() const;
    void UpdateOrbit(const Input& input, float deltaSeconds);
    void UpdateFollow(const Input& input, float deltaSeconds);

    DirectX::XMFLOAT3 m_target{0.0f, 8.0f, 0.0f};
    float m_yaw = 0.62f;
    // 默认 3/4 视角：低仰角俯视（≈15.5°）+ 略宽 FOV，让地平线上方留出一条天空带给云穹/云团
    float m_pitch = 0.27f;
    float m_distance = 400.0f;
    float m_fovY = 0.90f;       // ≈ 51.6°
    float m_near = 0.5f;
    float m_far = 2400.0f;
    float m_aspect = 16.0f / 9.0f;
    float m_jitterX = 0.0f;    // TAA 抖动（NDC）
    float m_jitterY = 0.0f;

    // 鼠标拖拽（左键用绝对坐标差分，右键用捕获增量）
    bool m_dragging = false;
    float m_lastMouseX = 0.0f;
    float m_lastMouseY = 0.0f;

    // ── A-03 Follow 模式状态 ──
    Mode m_mode = Mode::Orbit;
    DirectX::XMFLOAT3 m_followTarget{0.0f, 1.6f, 0.0f};  // 假位姿点（身高 1.6 m）
    float m_followYaw = 0.0f;       // 跟随用的环绕角（独立于 Orbit 的 m_yaw）
    float m_followPitch = 0.35f;    // 跟随俯仰（略高于 Orbit）
    float m_followDistance = 8.0f;   // 跟随吊臂长度
    float m_returnTimer = 0.0f;     // 松手后距上次 RMB 的时间（>1.2 s 回正）
    bool m_wasRMBHeld = false;
    float m_headingYaw = 0.0f;      // 目标朝向 yaw（角色/船），回正目标
    bool m_boating = false;         // 航行模式标志（拉远 + 高俯视）
    bool m_followMoving = false;    // 步行移动输入（true 时不允许自动回正，防 camera-relative 绕圈）

    // ── P0.5 漫游镜头状态（R 复位到进入时的机位） ──
    DirectX::XMFLOAT3 m_roamHomeTarget{0.0f, 0.0f, 0.0f};
    float m_roamHomeYaw = 0.0f;
    float m_roamHomePitch = 0.0f;
    float m_roamHomeDistance = 0.0f;
};

}  // namespace si
