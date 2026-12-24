#include "core/Timer.h"

#include <windows.h>

#include <algorithm>

namespace si {

double Timer::Now() const {
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) / static_cast<double>(m_freq);
}

void Timer::Start() {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    m_freq = f.QuadPart;

    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    m_prev = c.QuadPart;
    m_start = c.QuadPart;
    m_delta = 1.0 / 60.0;
    m_smoothed = 1.0 / 60.0;
    m_total = 0.0;
    m_frames = 0;
}

void Timer::Tick() {
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    const double raw = static_cast<double>(c.QuadPart - m_prev) / static_cast<double>(m_freq);
    m_prev = c.QuadPart;

    // 断点/窗口拖动会带来巨大跳变，钳制后再做指数平滑
    m_delta = std::clamp(raw, 0.0, 0.1);
    m_smoothed = m_smoothed * 0.9 + m_delta * 0.1;
    m_total += m_delta;
    ++m_frames;
}

}  // namespace si
