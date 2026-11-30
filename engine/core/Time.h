#pragma once

#include <chrono>
#include <cstdint>

namespace tungsten {

class Clock {
public:
    Clock();

    // Advances the clock and returns elapsed seconds since last Tick().
    float Tick();

    // Total seconds elapsed since clock creation or Reset().
    double ElapsedSeconds() const;

    void Reset();

private:
    using SteadyClock = std::chrono::steady_clock;
    SteadyClock::time_point m_startTime;
    SteadyClock::time_point m_lastTime;
};

class FrameStats {
public:
    void RecordFrame(float frameDt);
    void Reset();

    float GetFps() const { return m_fps; }
    float GetAverageFrameMs() const { return m_avgFrameMs; }
    float GetLastFrameMs() const { return m_lastFrameMs; }
    uint64_t GetFrameCount() const { return m_totalFrames; }

private:
    float m_fps = 0.0f;
    float m_avgFrameMs = 0.0f;
    float m_lastFrameMs = 0.0f;
    float m_windowAccum = 0.0f;
    uint32_t m_windowFrames = 0;
    uint64_t m_totalFrames = 0;
};

class FixedTimestepAccumulator {
public:
    explicit FixedTimestepAccumulator(float fixedDt = 1.0f / 60.0f, float maxFrameDt = 0.25f);

    // Clamps frameDt to [0, maxFrameDt] and adds it to the accumulator.
    void Accumulate(float frameDt);

    // Consumes one fixed step if available; returns true while steps remain.
    bool Step();

    // Interpolation factor in [0, 1] for rendering between previous and current physics states.
    float Alpha() const;

    void SetFixedDt(float fixedDt);
    float GetFixedDt() const { return m_fixedDt; }

    void SetMaxFrameDt(float maxFrameDt);
    float GetMaxFrameDt() const { return m_maxFrameDt; }

    float GetAccumulator() const { return m_accumulator; }
    uint64_t GetTotalSteps() const { return m_totalSteps; }

    void Reset();

private:
    float m_fixedDt;
    float m_maxFrameDt;
    float m_accumulator = 0.0f;
    uint64_t m_totalSteps = 0;
};

} // namespace tungsten
