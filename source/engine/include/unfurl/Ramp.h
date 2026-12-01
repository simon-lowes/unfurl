#pragma once

#include <cstddef>

namespace unfurl
{
    /** A value that moves linearly to its target over a fixed number of samples, for
        parameters that would click if they jumped (mix, output gain). */
    class Ramp
    {
    public:
        void prepare (double sampleRate, double rampSeconds) noexcept
        {
            length = static_cast<int> (sampleRate * rampSeconds);
            if (length < 1)
                length = 1;
        }

        void setTarget (float newTarget) noexcept
        {
            if (! (newTarget < target || newTarget > target))
                return;

            target = newTarget;
            remaining = length;
            step = (target - current) / static_cast<float> (length);
        }

        void snap (float value) noexcept
        {
            current = target = value;
            remaining = 0;
        }

        float next() noexcept
        {
            if (remaining > 0)
            {
                --remaining;
                current = remaining == 0 ? target : current + step;
            }

            return current;
        }

        bool isRamping() const noexcept { return remaining > 0; }
        float value() const noexcept { return current; }
        float targetValue() const noexcept { return target; }

    private:
        float current = 0.0f, target = 0.0f, step = 0.0f;
        int length = 1, remaining = 0;
    };
} // namespace unfurl
