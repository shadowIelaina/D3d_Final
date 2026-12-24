#pragma once
// 相机：默认斜俯视 45° 全景；支持键盘环绕平移、鼠标拖拽旋转、滚轮推拉。
// 约定 LH（左手坐标系），矩阵行主序，与 HLSL 的 row_major + mul(v, M) 一致。
#include <DirectXMath.h>

namespace si {

class Input;

class Camera {
public:
    void Reset();

    // 每帧调用：处理输入并更新内部状态
    void Update(const Input& input, float deltaSeconds, float aspect);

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
    const DirectX::XMFLOAT3& Target() const { return m_target; }

private:
    DirectX::XMFLOAT3 EyePosition() const;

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
};

}  // namespace si
