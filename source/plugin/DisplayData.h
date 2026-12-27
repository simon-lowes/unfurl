#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace unfurl
{
    /** One analysis frame's worth of what the interface draws, handed from the audio thread
        through a TripleBuffer. */
    struct DisplayFrame
    {
        static constexpr std::size_t maxBands = 64;

        std::size_t numBands = 0;
        std::array<float, maxBands> centresHz {};
        std::array<float, maxBands> inputDb {};    // followed band levels (dB density)
        std::array<float, maxBands> targetDb {};   // target curve at each band
        std::array<float, maxBands> gainDb {};     // gain applied (balance plus Squash)
        std::array<float, maxBands> squashDb {};   // Squash's part of it (its reduction where Focus lets it act)
        std::uint64_t frame = 0;
        double sampleRate = 0.0;                   // the audio's, so nothing is drawn above Nyquist (0: not known)
        bool hasSignal = false;
    };
} // namespace unfurl
