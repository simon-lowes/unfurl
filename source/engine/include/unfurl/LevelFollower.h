#pragma once

#include <cstddef>
#include <vector>

namespace unfurl
{
    /** Follows per-band levels in dB over time: a one-pole smoother per band with separate
        attack (level rising) and release (level falling) times, updated once per analysis
        frame.

        Below the gate (the frame's mean band level under gateDb) the levels hold, so
        silence and fades don't drag the measured balance about. The first frame above the
        gate after a reset is taken as it is. */
    class LevelFollower
    {
    public:
        void prepare (std::size_t numBands, double framesPerSecond);
        void reset() noexcept;

        void setTimes (float attackSeconds, float releaseSeconds) noexcept;
        void setGate (float gateDb) noexcept { gate = gateDb; }

        /** Takes one frame of band levels in dB; returns false (and holds) if it was gated. */
        bool process (const float* frameDb) noexcept;

        const std::vector<float>& levels() const noexcept { return smoothed; }
        bool hasLevels() const noexcept { return primed; }

        static float meanDb (const float* db, std::size_t count) noexcept;

    private:
        std::vector<float> smoothed;
        double frameRate = 100.0;
        float attackCoeff = 0.0f, releaseCoeff = 0.0f;
        float gate = -90.0f;
        bool primed = false;
    };
} // namespace unfurl
