#include "engine/core/Time.h"

#include <algorithm>

namespace tungsten {

Clock::Clock() {
    Reset();
}

void Clock::Reset() {
    m_startTime = SteadyClock::now();
    m_lastTime = m_startTime;
}

float Clock::Tick() {
    const auto now = SteadyClock::now();
    const float dt = std::chrono::duration<float>(now - m_lastTime).count();
    m_lastTime = now;
    return dt;
}

double Clock::ElapsedSeconds() const {
    return std::chrono::duration<double>(SteadyClock::now() - m_startTime).count();
}

void FrameStats::RecordFrame(float frameDt) {
    const float clampedDt = std::max(frameDt, 0.0f);
    m_lastFrameMs = clampedDt * 1000.0f;
    m_windowAccum += clampedDt;
    ++m_windowFrames;
    ++m_totalFrames;

    if (m_windowAccum >= 0.25f) {
        m_fps = static_cast<float>(m_windowFrames) / m_windowAccum;
        m_avgFrameMs = (m_windowAccum / static_cast<float>(m_windowFrames)) * 1000.0f;
        m_windowAccum = 0.0f;
        m_windowFrames = 0;
    } else if (m_totalFrames == 1 && clampedDt > 0.0f) {
        m_fps = 1.0f / clampedDt;
        m_avgFrameMs = m_lastFrameMs;
    }
}

void FrameStats::Reset() {
    m_fps = 0.0f;
    m_avgFrameMs = 0.0f;
    m_lastFrameMs = 0.0f;
    m_windowAccum = 0.0f;
    m_windowFrames = 0;
    m_totalFrames = 0;
}

FixedTimestepAccumulator::FixedTimestepAccumulator(float fixedDt, float maxFrameDt)
    : m_fixedDt(fixedDt > 0.0f ? fixedDt : (1.0f / 60.0f))
    , m_maxFrameDt(maxFrameDt > 0.0f ? maxFrameDt : 0.25f) {}

void FixedTimestepAccumulator::Accumulate(float frameDt) {
    const float clamped = std::clamp(frameDt, 0.0f, m_maxFrameDt);
    m_accumulator += clamped;
}

bool FixedTimestepAccumulator::Step() {
    if (m_accumulator + 1e-6f >= m_fixedDt) {
        m_accumulator = std::max(0.0f, m_accumulator - m_fixedDt);
        ++m_totalSteps;
        return true;
    }
    return false;
}

float FixedTimestepAccumulator::Alpha() const {
    if (m_fixedDt <= 0.0f) {
        return 1.0f;
    }
    return std::clamp(m_accumulator / m_fixedDt, 0.0f, 1.0f);
}

void FixedTimestepAccumulator::SetFixedDt(float fixedDt) {
    if (fixedDt > 0.0f) {
        m_fixedDt = fixedDt;
    }
}

void FixedTimestepAccumulator::SetMaxFrameDt(float maxFrameDt) {
    if (maxFrameDt > 0.0f) {
        m_maxFrameDt = maxFrameDt;
    }
}

void FixedTimestepAccumulator::Reset() {
    m_accumulator = 0.0f;
    m_totalSteps = 0;
}

} // namespace tungsten
