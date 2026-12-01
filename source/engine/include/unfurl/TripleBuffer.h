#pragma once

#include <array>
#include <atomic>
#include <cstdint>

namespace unfurl
{
    /** Hands the latest value of T from one writer thread to one reader thread without locks
        or allocation (the audio thread publishing display data to the interface). The writer
        never waits and the reader always gets the newest complete value; values in between
        may be skipped. */
    template <typename T>
    class TripleBuffer
    {
    public:
        /** The writer's buffer: fill it, then publish(). */
        T& back() noexcept { return buffers[backIndex]; }

        void publish() noexcept
        {
            // Swap the back buffer into the middle, flagged as fresh.
            const auto previous = middle.exchange (static_cast<std::uint8_t> (backIndex | freshBit), std::memory_order_acq_rel);
            backIndex = previous & indexMask;
        }

        /** Takes the newest published value if there is one; returns false if nothing new. */
        bool update() noexcept
        {
            if ((middle.load (std::memory_order_relaxed) & freshBit) == 0)
                return false;

            const auto previous = middle.exchange (frontIndex, std::memory_order_acq_rel);
            frontIndex = previous & indexMask;
            return true;
        }

        /** The reader's current value (the newest as of the last update()). */
        const T& front() const noexcept { return buffers[frontIndex]; }

    private:
        static constexpr std::uint8_t freshBit = 4, indexMask = 3;

        std::array<T, 3> buffers {};
        std::atomic<std::uint8_t> middle { 1 };
        std::uint8_t backIndex = 0, frontIndex = 2;
    };
} // namespace unfurl
