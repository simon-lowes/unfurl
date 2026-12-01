#pragma once

#include <cstddef>
#include <memory>
#include <vector>

namespace unfurl
{
    /** A real FFT of a fixed power-of-two size (at least 32), wrapping PFFFT.

        forward() takes size() real samples and writes the spectrum as interleaved complex
        pairs: bins 0 to size()/2 inclusive, so size() + 2 floats. inverse() takes the same
        layout back to size() real samples and is scaled so inverse (forward (x)) == x.

        All buffers are made in the constructor; forward() and inverse() never allocate and
        are safe on the audio thread. One object must not be used from two threads at once. */
    class Fft
    {
    public:
        explicit Fft (std::size_t size);
        ~Fft();

        Fft (const Fft&) = delete;
        Fft& operator= (const Fft&) = delete;

        std::size_t size() const noexcept { return n; }
        std::size_t numBins() const noexcept { return n / 2 + 1; }

        void forward (const float* input, float* spectrum) noexcept;
        void inverse (const float* spectrum, float* output) noexcept;

        static bool isValidSize (std::size_t size) noexcept;

    private:
        struct Setup;
        std::size_t n;
        std::unique_ptr<Setup> setup;
        float* work = nullptr;
        float* scratchIn = nullptr;
        float* scratchOut = nullptr;
    };
} // namespace unfurl
