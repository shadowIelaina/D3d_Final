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
    DirectX::XMMATRIX Proj() const;
    DirectX::XMMATRIX ViewProj() const;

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
    float m_pitch = 0.72f;      // ≈ 41°，视觉上接近 45° 斜俯视
    float m_distance = 400.0f;
    float m_fovY = 0.785f;      // 45°
    float m_near = 0.5f;
    float m_far = 2400.0f;
    float m_aspect = 16.0f / 9.0f;

    // 鼠标拖拽（左键用绝对坐标差分，右键用捕获增量）
    bool m_dragging = false;
    float m_lastMouseX = 0.0f;
    float m_lastMouseY = 0.0f;
};

}  // namespace si
