#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

namespace unfurl
{
    /** A fixed-capacity delay of a whole number of samples (the dry path's latency
        compensation). The delay can change while running; prepare() allocates. */
    class DelayLine
    {
    public:
        void prepare (std::size_t maxDelay)
        {
            buffer.assign (maxDelay + 1, 0.0f);
            write = 0;
            delay = std::min (delay, maxDelay);
        }

        void reset() noexcept
        {
            std::fill (buffer.begin(), buffer.end(), 0.0f);
            write = 0;
        }

        void setDelay (std::size_t samples) noexcept { delay = std::min (samples, buffer.size() - 1); }
        std::size_t getDelay() const noexcept { return delay; }

        float process (float x) noexcept
        {
            buffer[write] = x;
            auto read = write + buffer.size() - delay;
            if (read >= buffer.size())
                read -= buffer.size();
            write = (write + 1 == buffer.size()) ? 0 : write + 1;
            return buffer[read];
        }

    private:
        std::vector<float> buffer { 0.0f };
        std::size_t write = 0, delay = 0;
    };
} // namespace unfurl
