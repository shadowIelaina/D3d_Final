#pragma once
// 高精度计时（QPC），用于 CPU 帧时与 HUD 的 FPS 平滑
#include <cstdint>

namespace si {

class Timer {
public:
    void Start();

    // 每帧调用一次，更新 dt 与累计时间
    void Tick();

    // 本帧时长（秒），已钳制到 [0, 0.1] 防止断点后跳变
    double DeltaSeconds() const { return m_delta; }
    double TotalSeconds() const { return m_total; }
    double Fps() const { return m_delta > 1e-9 ? 1.0 / m_smoothed : 0.0; }
    double SmoothedDelta() const { return m_smoothed; }
    uint64_t FrameCount() const { return m_frames; }

private:
    double Now() const;

    int64_t m_freq = 0;
    int64_t m_prev = 0;
    int64_t m_start = 0;
    double m_delta = 1.0 / 60.0;
    double m_smoothed = 1.0 / 60.0;
    double m_total = 0.0;
    uint64_t m_frames = 0;
};

}  // namespace si
